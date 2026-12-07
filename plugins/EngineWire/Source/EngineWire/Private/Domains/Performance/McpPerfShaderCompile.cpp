#include "Domains/Performance/McpPerfPrivate.h"

#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Foundation/Viewport/McpScreenshotResample.h"
#include "HAL/PlatformTime.h"

// optimize_shaders answered "Ran recompileshaders all" as soon as the command returned, while every material it had
// queued was still compiling: the reply read as done for minutes of work it had only started. It now answers once the
// shader compile queue has drained, reporting how many jobs remain as it goes, so a long recompile becomes a task the
// client polls. A shader compile cannot be stopped part way (the engine cancels only one material's shader maps, and a
// material left half compiled draws with the default material), so a cancel says so and the compile runs to the end.
namespace McpPerformanceHandlers
{
namespace
{
constexpr double ProgressEverySeconds = 5.0;

struct FShaderWait
{
    FString Command;
    TSharedPtr<FJsonObject> Resp;
    double StartSeconds = 0.0;
    double LastProgressSeconds = 0.0;
    int32 MostJobs = 0;
};

void SendDone(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket,
    const FShaderWait& Wait)
{
    const double Seconds = FPlatformTime::Seconds() - Wait.StartSeconds;
    Wait.Resp->SetNumberField(TEXT("shaderJobs"), Wait.MostJobs);
    Wait.Resp->SetNumberField(TEXT("durationSeconds"), Seconds);
    Bridge.SendAutomationResponse(Socket, RequestId, true, Wait.MostJobs > 0
        ? FString::Printf(TEXT("Ran %s; its %d shader job(s) finished compiling in %.0f s."), *Wait.Command, Wait.MostJobs, Seconds)
        : FString::Printf(TEXT("Ran %s; no shader needed compiling."), *Wait.Command), Wait.Resp);
}
}

bool HandleOptimizeShaders(const FPerformanceActionContext& Context)
{
    FString Mode = TEXT("changed");
    Context.Payload->TryGetStringField(TEXT("mode"), Mode);
    bool bForceRecompile = false;
    Context.Payload->TryGetBoolField(TEXT("forceRecompile"), bForceRecompile);
    // "recompileshaders material" needs a material name and recompiled nothing without one, and any other mode
    // ran changed under the name it was given.
    if (!bForceRecompile && !Mode.Equals(TEXT("changed"), ESearchCase::IgnoreCase) && !Mode.Equals(TEXT("global"), ESearchCase::IgnoreCase))
    {
        Context.Bridge.SendAutomationError(Context.RequestingSocket, Context.RequestId, FString::Printf(TEXT("mode must "
            "be changed or global, got '%s'; forceRecompile true recompiles every shader. One material recompiles "
            "with manage_asset compile_material. Nothing was run."), *Mode), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (!GEditor)
    {
        Context.Bridge.SendAutomationError(Context.RequestingSocket, Context.RequestId, TEXT("Shaders recompile in the editor, and none is running."), TEXT("NO_EDITOR"));
        return true;
    }
    const FString Command = bForceRecompile ? FString(TEXT("recompileshaders all")) : TEXT("recompileshaders ") + Mode.ToLower();
    const TSharedRef<FShaderWait> Wait = MakeShared<FShaderWait>();
    Wait->Command = Command;
    Wait->StartSeconds = FPlatformTime::Seconds();
    Wait->LastProgressSeconds = Wait->StartSeconds;
    if (!GEngine->Exec(GEditor->GetEditorWorldContext().World(), *Command))
    {
        Context.Bridge.SendAutomationError(Context.RequestingSocket, Context.RequestId,
            FString::Printf(TEXT("The engine did not run '%s'"), *Command), TEXT("EXEC_FAILED"));
        return true;
    }
    Wait->Resp = McpHandlerUtils::CreateResultObject();
    Wait->Resp->SetStringField(TEXT("mode"), bForceRecompile ? FString(TEXT("all")) : Mode.ToLower());
    Wait->Resp->SetBoolField(TEXT("forceRecompile"), bForceRecompile);
    Wait->Resp->SetStringField(TEXT("command"), Command);
    Wait->MostJobs = McpShaderJobsRemaining();
    if (Wait->MostJobs == 0)
    {
        SendDone(Context.Bridge, Context.RequestId, Context.RequestingSocket, *Wait);
        return true;
    }

    // The editor's tick compiles and applies the results; this only watches the queue drain.
    const TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Context.Bridge);
    const FString RequestId = Context.RequestId;
    const TSharedPtr<FMcpBridgeWebSocket> Socket = Context.RequestingSocket;
    Context.Bridge.SendProgressUpdate(RequestId, 0.0f,
        FString::Printf(TEXT("Ran %s: %d shader job(s) compiling."), *Command, Wait->MostJobs), true);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakBridge, RequestId, Socket, Wait](float)
    {
        UEngineWireSubsystem* Bridge = WeakBridge.Get();
        if (!Bridge)
        {
            return false;
        }
        const int32 Jobs = McpShaderJobsRemaining();
        Wait->MostJobs = FMath::Max(Wait->MostJobs, Jobs);
        const double Now = FPlatformTime::Seconds();
        if (Jobs > 0)
        {
            if (Now - Wait->LastProgressSeconds >= ProgressEverySeconds)
            {
                Wait->LastProgressSeconds = Now;
                const float Percent = 100.0f * static_cast<float>(Wait->MostJobs - Jobs) / static_cast<float>(Wait->MostJobs);
                Bridge->SendProgressUpdate(RequestId, Percent,
                    FString::Printf(TEXT("%d of %d shader job(s) left."), Jobs, Wait->MostJobs), true);
            }
            return true;
        }
        Bridge->RunLatentReply(RequestId, TEXT("system_control optimize_shaders"), [Bridge, RequestId, Socket, Wait]()
        {
            SendDone(*Bridge, RequestId, Socket, *Wait);
        });
        return false;
    }), 0.25f);
    return true;
}
}
