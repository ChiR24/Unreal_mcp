#include "Core/Compatibility/McpVersionCompatibility.h"  // MUST be first - UE version compatibility macros

#include "EngineWireSubsystem.h"
#include "MCP/Transport/McpNativeTransport.h"
#include "McpConnectionManager.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Core/Subsystem/EngineWireSubsystemResponseSanitization.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Domains/Log/McpLogHistory.h"
#include "Domains/Log/McpLogReaders.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "Async/Async.h"

/**
 * Custom output device that captures all log output and streams it via WebSocket.
 * Thread-safe implementation using AsyncTask for game thread dispatch.
 */
class FMcpLogOutputDevice : public FOutputDevice
{
public:
    explicit FMcpLogOutputDevice(UEngineWireSubsystem* InSubsystem)
        : Subsystem(InSubsystem)
    {
    }

    // Called on the thread that logged, as the history is: a device the engine buffers is given a worker thread's line
    // later, on the game thread, inside whatever request runs then, and the line would be read as that request's.
    bool CanBeUsedOnAnyThread() const override { return true; }
    bool CanBeUsedOnMultipleThreads() const override { return true; }

    virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
    {
        // A destroyed subsystem has no one to send to; its own lines would log again (FName compares: no string per line).
        if (!V || !Subsystem.IsValid() || Category == LogEngineWireSubsystem.GetCategoryName())
        {
            return;
        }
        static const FName McpLogNoisyCategories[] = {FName(TEXT("LogRHI")), FName(TEXT("LogEOSSDK")), FName(TEXT("LogCsvProfiler"))};
        for (const FName& Noisy : McpLogNoisyCategories)
        {
            if (Category == Noisy)
            {
                return;
            }
        }
        // Inline, only what is known nowhere else: whose request logged it and what it names by a bare name, taken on the
        // thread that logged it (McpLogReaders). The text filters and the sanitizer run in the game-thread task, so a
        // worker thread logging thousands of lines pays a copy and a lookup each, not a redaction.
        FString Logged(V);
        FString NamedThere = McpLogReaders::NamedNow(Logged);
        AsyncTask(ENamedThreads::GameThread,
            [WeakSubsystem = Subsystem, Raw = MoveTemp(Logged), Verbosity, Category, Caller = McpLogReaders::CallerNow(), Named = MoveTemp(NamedThere)]()
        {
            UEngineWireSubsystem* StrongSubsystem = WeakSubsystem.Get();
            if (!StrongSubsystem || IsNoise(Raw, Verbosity, Category))
            {
                return;
            }
            // Never asks the engine which content mounts are registered: a task can run while the game thread waits
            // inside a mount or dismount that holds the engine's mount lock.
            const FString Message = EngineWireSubsystemResponse::SanitizeEngineErrorForResponse(Raw, /*bNameMounts=*/false).Left(2048);
            TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
            Payload->SetStringField(TEXT("category"), Category.ToString());
            Payload->SetStringField(TEXT("verbosity"), ToString(static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask)));
            Payload->SetStringField(TEXT("message"), Message);

            TSharedRef<FJsonObject> Event = MakeShared<FJsonObject>();
            Event->SetStringField(TEXT("type"), TEXT("automation_event"));
            Event->SetStringField(TEXT("event"), TEXT("log"));
            Event->SetObjectField(TEXT("payload"), Payload);

            // The subscribers it goes to are chosen by what each may read.
            StrongSubsystem->BroadcastAutomationEvent(Event, [&Caller, &Message, &Named](const FMcpCapabilityPrincipal& Viewer)
            {
                return McpLogReaders::MayRead(Viewer, Caller, Message, Named);
            });
        });
    }

private:
    // Known engine noise: a missing ProfileVisualizerStyle resource, and the stat commands' "no thread with id".
    static bool IsNoise(const FString& Raw, ELogVerbosity::Type Verbosity, const FName& Category)
    {
        static const FName McpLogSlateStyle(TEXT("LogSlateStyle"));
        static const FName McpLogStats(TEXT("LogStats"));
        return (Verbosity == ELogVerbosity::Warning && Category == McpLogSlateStyle && Raw.Contains(TEXT("Missing Resource from 'ProfileVisualizerStyle'"))) ||
            (Category == McpLogStats && Raw.Contains(TEXT("There is no thread with id")));
    }

    TWeakObjectPtr<UEngineWireSubsystem> Subsystem;
};

void UEngineWireSubsystem::ReconcileLogCaptureDevice()
{
    if (!LogCaptureDevice.IsValid())
    {
        return;
    }

    const bool bHasNativeSubscribers =
        NativeTransport && NativeTransport->HasLogEventSubscribers();
    const bool bHasWebSocketSubscribers =
        ConnectionManager.IsValid() && ConnectionManager->HasLogSubscribers();
    if (bHasNativeSubscribers || bHasWebSocketSubscribers)
    {
        return;
    }

    if (GLog)
    {
        GLog->RemoveOutputDevice(LogCaptureDevice.Get());
    }
    LogCaptureDevice.Reset();
}

bool UEngineWireSubsystem::HandleLogAction(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    // Its one caller, system_control's dispatcher, has refused a missing payload already.
    const FString SubAction = GetJsonStringField(Payload, TEXT("subAction"));

    auto SendLogSubscriptionResponse = [this, RequestingSocket, &RequestId](
        const FString& ResponseAction,
        const bool bSubscribed,
        const bool bWasAlreadySubscribed,
        const FString& Message) -> void
    {
        TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
        Result->SetBoolField(TEXT("subscribed"), bSubscribed);
        if (ResponseAction == TEXT("subscribe"))
        {
            Result->SetBoolField(TEXT("wasAlreadySubscribed"), bWasAlreadySubscribed);
        }

        SendAutomationResponse(
            RequestingSocket,
            RequestId,
            true,
            Message,
            Result,
            FString());
    };

    // -------------------------------------------------------------------------
    // subscribe: Enable log streaming
    // -------------------------------------------------------------------------
    if (SubAction == TEXT("subscribe"))
    {
        const bool bWasAlreadySubscribed = LogCaptureDevice.IsValid();
        if (NativeTransport)
        {
            NativeTransport->SetLogEventSubscriptionForRequest(
                RequestId, true);
        }
        if (ConnectionManager.IsValid() && RequestingSocket.IsValid())
        {
            ConnectionManager->SetLogSubscription(RequestingSocket, true);
        }
        SendLogSubscriptionResponse(TEXT("subscribe"), true, bWasAlreadySubscribed,
            McpCapabilityPrincipal::ActiveRequestIsPathRestricted()
                ? TEXT("Subscribed to editor logs: a caller held to paths is sent the lines its own requests log.")
                : TEXT("Subscribed to editor logs."));

        if (!LogCaptureDevice.IsValid())
        {
            // Register only after the request response is sent. Adding the output
            // device first can capture response-side logging and starve the
            // waiting bridge client under high log volume.
            LogCaptureDevice = MakeShared<FMcpLogOutputDevice>(this);
            GLog->AddOutputDevice(LogCaptureDevice.Get());
        }
        return true;
    }

    // -------------------------------------------------------------------------
    // unsubscribe: Disable log streaming
    // -------------------------------------------------------------------------
    if (SubAction == TEXT("unsubscribe"))
    {
        if (NativeTransport)
        {
            NativeTransport->SetLogEventSubscriptionForRequest(
                RequestId, false);
        }
        if (ConnectionManager.IsValid() && RequestingSocket.IsValid())
        {
            ConnectionManager->SetLogSubscription(RequestingSocket, false);
        }
        SendLogSubscriptionResponse(TEXT("unsubscribe"), false, LogCaptureDevice.IsValid(),
            TEXT("Unsubscribed from editor logs."));

        ReconcileLogCaptureDevice();
        return true;
    }

    // -------------------------------------------------------------------------
    // read_log: the recent log history, no subscription needed
    // -------------------------------------------------------------------------
    if (SubAction == TEXT("read_log"))
    {
        double RequestedLines = GetJsonNumberField(Payload, TEXT("lines"), 100.0);
        const int32 MaxLines = FMath::Clamp(static_cast<int32>(RequestedLines), 1, 1000);
        const ELogVerbosity::Type ParsedVerbosity =
            ParseLogVerbosityFromString(GetJsonStringField(Payload, TEXT("minVerbosity")));
        // Missing/unknown -> Log; "verbose" returns everything (VeryVerbose too), as the record documents.
        const ELogVerbosity::Type MinVerbosity =
            ParsedVerbosity == ELogVerbosity::NoLogging ? ELogVerbosity::Log
            : ParsedVerbosity == ELogVerbosity::Verbose ? ELogVerbosity::VeryVerbose
            : ParsedVerbosity;

        int32 Matched = 0;
        // Live Coding tells the editor log only "failed, please see Live
        // console". The console's own log covers patching; the compiler errors
        // behind a failure are in UnrealBuildTool's log, since UBT is what the
        // console runs to compile. UBT picks that folder exactly this way.
        const FString Source = GetJsonStringField(Payload, TEXT("source")).ToLower();
        double RunsBack = GetJsonNumberField(Payload, TEXT("runsBack"), 1.0);
        const int32 Run = FMath::Clamp(static_cast<int32>(RunsBack), 1, 20);
        const FString FilePath = Source == TEXT("livecoding") ? FMcpLogHistory::LiveCodingLogPath()
            : Source == TEXT("previous") ? FMcpLogHistory::PreviousRunLogPath(Run)
            : Source != TEXT("build") ? FString()
            : FApp::IsEngineInstalled()
            ? FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("UnrealBuildTool/Log.txt"))
            : FPaths::Combine(FPaths::EngineDir(), TEXT("Programs/UnrealBuildTool/Log.txt"));
        // A log file has no parsed category or verbosity to filter on; they used to be dropped silently.
        if (!Source.IsEmpty() && Source != TEXT("editor") &&
            (!GetJsonStringField(Payload, TEXT("category")).IsEmpty() || !GetJsonStringField(Payload, TEXT("minVerbosity")).IsEmpty()))
        {
            SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("category and minVerbosity only filter the editor log; with source %s use filter (text, | for alternatives) instead."), *Source),
                TEXT("INVALID_ARGUMENT"));
            return true;
        }
        // A log file was written by no request of this editor run: it is the whole editor's (McpLogReaders).
        const TCHAR* Record = Source == TEXT("previous") ? TEXT("The log of an earlier editor run records")
            : Source == TEXT("build") ? TEXT("UnrealBuildTool's log records")
            : Source == TEXT("livecoding") ? TEXT("Live Coding's log records") : nullptr;
        FString Refusal;
        if (Record && McpLogReaders::RefuseWholeEditorRecord(Record, Refusal))
        {
            SendAutomationError(RequestingSocket, RequestId, Refusal, TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
        if (Source == TEXT("previous") && FilePath.IsEmpty())
        {
            // Falling through would answer with THIS run's log instead.
            SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("No log from %d editor run(s) back was found."), Run), TEXT("NOT_FOUND"));
            return true;
        }
        // Every line is searched once per alternative: a few is what a reader types.
        constexpr int32 MaxLogFilterAlternatives = 16;
        const FString Filter = GetJsonStringField(Payload, TEXT("filter"));
        TArray<FString> Alternatives;
        if (Filter.ParseIntoArray(Alternatives, TEXT("|"), true) > MaxLogFilterAlternatives || Filter.Len() > 1024)
        {
            SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("filter takes at most %d alternatives and 1024 characters."), MaxLogFilterAlternatives),
                TEXT("INVALID_ARGUMENT"));
            return true;
        }
        // Lines come back as a reply shows them (redacted), and the filter is matched against that form.
        const TArray<FString> Lines = !FilePath.IsEmpty()
            ? FMcpLogHistory::ReadFileTail(FilePath, MaxLines, Filter, Matched)
            : FMcpLogHistory::Get().Read(MaxLines, Filter, GetJsonStringField(Payload, TEXT("category")), MinVerbosity,
                                         Matched);
        TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
        Result->SetArrayField(TEXT("lines"), McpHandlerUtils::ToJsonStringArray(Lines));
        Result->SetNumberField(TEXT("returned"), Lines.Num());
        Result->SetNumberField(TEXT("matched"), Matched);
        if (!FilePath.IsEmpty())
        {
            // Which run a "previous" read landed on: the name carries its start time.
            Result->SetStringField(TEXT("logFile"), FPaths::GetCleanFilename(FilePath));
        }
        SendAutomationResponse(RequestingSocket, RequestId, true,
            FString::Printf(TEXT("Read %d of %d matching log line(s)."), Lines.Num(), Matched),
            Result, FString());
        return true;
    }

    SendAutomationError(RequestingSocket, RequestId,
        TEXT("Unknown subAction."), TEXT("INVALID_SUBACTION"));
    return true;
}
