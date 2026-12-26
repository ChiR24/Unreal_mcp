#include "EngineWireSubsystem.h"

#include "HAL/PlatformTLS.h"
#include "Core/Subsystem/EngineWireSubsystemResponseSanitization.h"
#include "Core/Subsystem/McpEnsureReport.h"
#include "Core/Subsystem/McpRequestErrorDevice.h"

static constexpr int32 MaxCapturedRequestMessages = 32;
static constexpr int32 MaxCapturedRequestMessageChars = 1024;

static void AppendSanitized(TArray<FString>& Out, const TArray<FString>& Messages)
{
    for (const FString& Message : Messages)
    {
        Out.Add(EngineWireSubsystemResponse::SanitizeEngineErrorForResponse(Message));
    }
}

static bool IsKnownBenignMcpCompilerWarning(const FString& Message)
{
    return Message.Contains(TEXT("CooldownGameplayEffectClass"), ESearchCase::IgnoreCase) &&
           (Message.Contains(TEXT("no tags"), ESearchCase::IgnoreCase) ||
            Message.Contains(TEXT("grant any tags"), ESearchCase::IgnoreCase) ||
            Message.Contains(TEXT("grants no tag"), ESearchCase::IgnoreCase) ||
            Message.Contains(TEXT("granting no tag"), ESearchCase::IgnoreCase));
}

// The engine's own noise while the automation framework lists its tests (run_build kind=tests): MetaSound logs one line
// per test it cannot tag, 32 a run, none about the call. Dropped, so a test run's reply keeps only its tests' warnings.
static bool IsEngineTestListNoise(const FString& Message)
{
    return Message.StartsWith(TEXT("[LogMetaSound] Failed to register automation test tags"));
}

// Linux's platform layer, in an editor with no display (-nullrhi, where SDL never starts), logs this for every query
// of the windowing system, and Slate's notification list asks on each frame a toast is up: it says nothing about the
// request it lands in, and counted as one of its engine warnings it failed checks that nothing was logged.
static bool IsHeadlessPlatformNoise(const FString& Message)
{
    return Message.StartsWith(TEXT("[LogInit] Querying IsUsingWayland before SDL is initialized"))
        || Message.StartsWith(TEXT("[LogInit] Querying IsUsingX11 before SDL is initialized"));
}

static void AddWarning(UEngineWireSubsystem::FRequestErrorCapture& Capture, const FString& Message)
{
    ++Capture.WarningCount;
    if (Capture.WarningMessages.Num() < MaxCapturedRequestMessages)
    {
        Capture.WarningMessages.Add(Message);
    }
    else
    {
        Capture.bWarningMessagesTruncated = true;
    }
}

// The engine's own line when a world's navigation system starts before any nav mesh is in it (every nav probe world
// of McpNavProbe, which makes its nav mesh afterwards): the crowd manager looks for one, finds none, and retries when
// one registers. Nothing about the call; read by models as a nav mesh that failed, so dropped.
static bool IsEngineNavSetupNoise(const FString& Message)
{
    return Message.StartsWith(TEXT("[LogCrowdFollowing] Unable to find RecastNavMesh instance while trying to create UCrowdManager instance"));
}

// A change of the scalability level sets some two hundred variables, and the engine says of each one that something set for
// good (r.SceneColorFormat, by a renderer feature). A call that sets one itself does so by the console, and is told. And of a
// command that is no variable (scalability) it says, once it was run thirty times, that looking it up is slow.
static bool IsConsoleNoise(const FString& Message)
{
    return Message.StartsWith(TEXT("[LogConsoleManager] ")) &&
           (Message.Contains(TEXT("with 'SetByScalability' was ignored")) || Message.Contains(TEXT("failed FindConsoleObject()")));
}

// Of an asset read again from its file the engine says that nothing replaces its import notes, which are made anew at every
// read and which nothing refers to: 72 lines for 24 models.
static bool IsReloadNoise(const FString& Message)
{
    return Message.StartsWith(TEXT("[LogUObjectGlobals] ReloadPackage failed to find a replacement object")) && Message.Contains(TEXT("AssetImportData_"));
}

FMcpRequestErrorDevice::FMcpRequestErrorDevice(
    UEngineWireSubsystem* InSubsystem)
    : Subsystem(InSubsystem)
{
}

void FMcpRequestErrorDevice::Serialize(
    const TCHAR* V,
    ELogVerbosity::Type Verbosity,
    const FName& Category)
{
    if (Verbosity != ELogVerbosity::Error && Verbosity != ELogVerbosity::Warning)
    {
        return;
    }
    if (!Subsystem)
    {
        return;
    }

    FScopeLock Lock(&Subsystem->ErrorCaptureMutex);
    auto& Capture = Subsystem->CurrentErrorCapture;
    if (!Capture.bActive ||
        Capture.CapturingThreadId != FPlatformTLS::GetCurrentThreadId())
    {
        return;
    }

    // A handled ensure's report is one warning naming the condition and the ensure's message (McpEnsureReport.h).
    FString EnsureText;
    switch (McpEnsureReport::Classify(V, Verbosity, Category, Capture.EnsureReportState, EnsureText))
    {
    case McpEnsureReport::ELine::Skip:
        return;
    case McpEnsureReport::ELine::Condition:
        Capture.EnsureWarning = Capture.WarningMessages.Num();
        AddWarning(Capture, TEXT("[ensure] the engine noted a failed assumption of its own and carried on: ") + EnsureText);
        return;
    case McpEnsureReport::ELine::Message:
        if (Capture.WarningMessages.IsValidIndex(Capture.EnsureWarning))
        {
            Capture.WarningMessages[Capture.EnsureWarning] += TEXT(" ") + EnsureText;
        }
        return;
    default:
        break;
    }

    FString Message = FString::Printf(TEXT("[%s] %s"), *Category.ToString(), V);
    if (IsEngineTestListNoise(Message) || IsHeadlessPlatformNoise(Message) || IsEngineNavSetupNoise(Message) || IsConsoleNoise(Message) || IsReloadNoise(Message))
    {
        return;
    }
    if (Message.Len() > MaxCapturedRequestMessageChars)
    {
        Message = Message.Left(MaxCapturedRequestMessageChars) + TEXT("[TRUNCATED]");
    }

    const bool bTreatAsWarning =
        Verbosity == ELogVerbosity::Warning ||
        IsKnownBenignMcpCompilerWarning(Message);
    if (!bTreatAsWarning)
    {
        ++Capture.ErrorCount;
        if (Capture.ErrorMessages.Num() < MaxCapturedRequestMessages)
        {
            Capture.ErrorMessages.Add(Message);
        }
        else
        {
            Capture.bErrorMessagesTruncated = true;
        }
        return;
    }

    AddWarning(Capture, Message);
}

bool FMcpRequestErrorDevice::CanBeUsedOnAnyThread() const
{
    return true;
}

bool FMcpRequestErrorDevice::CanBeUsedOnMultipleThreads() const
{
    return true;
}

void UEngineWireSubsystem::FRequestErrorCapture::Reset()
{
    ErrorMessages.Empty();
    WarningMessages.Empty();
    ErrorCount = 0;
    WarningCount = 0;
    bErrorMessagesTruncated = false;
    bWarningMessagesTruncated = false;
    CapturingThreadId = 0;
    bActive = false;
    EnsureReportState = 0;
    EnsureWarning = INDEX_NONE;
}

void UEngineWireSubsystem::BeginErrorCapture()
{
    if (!RequestErrorDevice.IsValid())
    {
        RequestErrorDevice = MakeShared<FMcpRequestErrorDevice>(this);
    }

    {
        FScopeLock Lock(&ErrorCaptureMutex);
        CurrentErrorCapture.Reset();
        CurrentErrorCapture.CapturingThreadId = FPlatformTLS::GetCurrentThreadId();
        CurrentErrorCapture.bActive = true;
    }

    if (GLog && RequestErrorDevice.IsValid())
    {
        GLog->AddOutputDevice(RequestErrorDevice.Get());
    }
}

TArray<FString> UEngineWireSubsystem::EndErrorCapture()
{
    if (GLog && RequestErrorDevice.IsValid())
    {
        GLog->RemoveOutputDevice(RequestErrorDevice.Get());
    }

    FScopeLock Lock(&ErrorCaptureMutex);
    TArray<FString> AllMessages;
    AllMessages.Reserve(
        CurrentErrorCapture.ErrorMessages.Num() +
        CurrentErrorCapture.WarningMessages.Num());
    AppendSanitized(AllMessages, CurrentErrorCapture.ErrorMessages);
    AppendSanitized(AllMessages, CurrentErrorCapture.WarningMessages);
    CurrentErrorCapture.bActive = false;
    CurrentErrorCapture.CapturingThreadId = 0;
    return AllMessages;
}

// Request id -> the warnings its earlier brackets captured (game thread). The crash notice a dispatch logs, or an engine
// warning before a playtest or a test run answers, reached no reply: the latent reply opened a fresh capture.
// ponytail: a call that never answers leaves its entry; past 64 the map starts over, add expiry if that ever matters.
static TMap<FString, TArray<FString>> GHeldWarnings;

void UEngineWireSubsystem::HoldCapturedWarnings(const FString& RequestId)
{
    FScopeLock Lock(&ErrorCaptureMutex);
    if (RequestId.IsEmpty() || CurrentErrorCapture.WarningMessages.Num() == 0)
    {
        return;
    }
    if (GHeldWarnings.Num() >= 64 && !GHeldWarnings.Contains(RequestId))
    {
        GHeldWarnings.Reset();
    }
    GHeldWarnings.Add(RequestId, CurrentErrorCapture.WarningMessages);
}

void UEngineWireSubsystem::ReturnHeldWarnings(const FString& RequestId)
{
    TArray<FString> Held;
    if (!GHeldWarnings.RemoveAndCopyValue(RequestId, Held))
    {
        return;
    }
    FScopeLock Lock(&ErrorCaptureMutex);
    for (const FString& Line : Held)
    {
        if (CurrentErrorCapture.WarningMessages.Num() < MaxCapturedRequestMessages)
        {
            CurrentErrorCapture.WarningMessages.Add(Line);
        }
    }
    CurrentErrorCapture.WarningCount += Held.Num();
}

bool UEngineWireSubsystem::HasCapturedErrors() const
{
    FScopeLock Lock(&ErrorCaptureMutex);
    return CurrentErrorCapture.ErrorCount > 0;
}

int32 UEngineWireSubsystem::GetCapturedErrorCount() const
{
    FScopeLock Lock(&ErrorCaptureMutex);
    return CurrentErrorCapture.ErrorCount;
}

void UEngineWireSubsystem::ForgetCapturedMessages(TFunctionRef<bool(const FString&)> Matches)
{
    FScopeLock Lock(&ErrorCaptureMutex);
    CurrentErrorCapture.ErrorCount -= CurrentErrorCapture.ErrorMessages.RemoveAll(Matches);
    CurrentErrorCapture.WarningCount -= CurrentErrorCapture.WarningMessages.RemoveAll(Matches);
}

UEngineWireSubsystem::FRequestErrorCapture UEngineWireSubsystem::CopyErrorCapture() const
{
    FScopeLock Lock(&ErrorCaptureMutex);
    return CurrentErrorCapture;
}

TArray<FString> UEngineWireSubsystem::GetCapturedErrorMessages() const
{
    FScopeLock Lock(&ErrorCaptureMutex);
    TArray<FString> SanitizedMessages;
    AppendSanitized(SanitizedMessages, CurrentErrorCapture.ErrorMessages);
    return SanitizedMessages;
}

TArray<FString> UEngineWireSubsystem::GetCapturedWarningMessages() const
{
    FScopeLock Lock(&ErrorCaptureMutex);
    TArray<FString> SanitizedMessages;
    AppendSanitized(SanitizedMessages, CurrentErrorCapture.WarningMessages);
    return SanitizedMessages;
}
