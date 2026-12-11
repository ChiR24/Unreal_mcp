// Copyright (c) 2025 EngineWire Contributors

// compile_sweeteners and audit_sweeteners once the graph is read back: the proof's renders run from the core ticker
// (McpMetaSoundRender), so the game thread is free while the graphs build, and what they are heard to hold, with the
// hours of replayed ticks the statistics read, is worked out on a worker (EndProve reads only what the run owns); the
// call answers once that is in, in its request's brackets (McpAudioLatentReply). A compile's asset is saved and its
// emitters placed before the proof, in the handler's bracket: what that bracket changed is checked into the reply then,
// and the reply counts its undo step, as set_property's watch answers after its own bracket (McpPropObjectWatch).

#include "Domains/Audio/Soundscape/McpSweetenerSteps.h"

#if MCP_HAS_SWEETENERS
#include "Async/Async.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Core/Journal/McpValidateDelta.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Music/McpMusicSteps.h"
#include "Domains/ControlActor/Placement/Audit/McpChangeWatch.h"

namespace McpSweetenerSteps
{
namespace
{
struct FRun
{
    TWeakObjectPtr<UEngineWireSubsystem> Self;
    FString RequestId, Action, AssetPath;
    TSharedPtr<FMcpBridgeWebSocket> Socket;
    TSharedPtr<FJsonObject> Resp;
    bool bCompile = false;
    McpSweeteners::FSpec Spec;
    McpSweeteners::FWritten Written;
    FProving Proving;
    TArray<McpMetaSoundRender::FRendered> Out;
    double Hours = 1.0;
    int32 Emitters = 0;
};

void Reply(UEngineWireSubsystem& Self, FRun& Run)
{
    const FProof& Proof = Run.Proving.Proof;
    Run.Resp->SetObjectField(Run.bCompile ? TEXT("proof") : TEXT("audit"), ProofJson(Proof));
    Run.Resp->SetStringField(TEXT("assetPath"), Run.AssetPath);
    Run.Resp->SetStringField(TEXT("seedInput"), McpSweeteners::SeedInput.ToString());
    Run.Resp->SetNumberField(TEXT("probability"), McpMusicSteps::Round(Run.Written.Probability, 1e-7));
    Run.Resp->SetNumberField(TEXT("tickSeconds"), McpMusicSteps::Round(Run.Written.PeriodS, 1e-6));
    const FString Message = FString::Printf(TEXT("%s: %d one-shots, %.2f a minute on a %.3f s tick, %d emitters; %s %s (%d rules missed)."), *Run.AssetPath, Run.Spec.Sounds.Num(),
                                            Run.Spec.RatePerMinute, Run.Spec.PeriodS, Run.Emitters, Run.bCompile ? TEXT("proof") : TEXT("audit"), Proof.Failed == 0 ? TEXT("pass") : TEXT("fail"),
                                            Proof.Failed);
    Run.Resp->SetStringField(TEXT("message"), Message);
    Self.SendAutomationResponse(Run.Socket, Run.RequestId, true, Message, Run.Resp);
}

// A proof that could not be rendered. An audit changed nothing; a compile's asset is saved and its emitters placed before
// its proof renders, so its refusal carries them (assetPath, emitters, removed, the undo steps the request left and the
// packages it changed), which the reply funnel adds only to a success, and says the compile stands unproven.
void Fail(UEngineWireSubsystem& Self, FRun& Run, const FString& Why, const FString& Code)
{
    if (!Run.bCompile)
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, Why, Code);
        return;
    }
    const FString Message = FString::Printf(TEXT("%s The compile stands, unproven: %s is saved and its %d emitters are placed."), *Why, *Run.AssetPath, Run.Emitters);
    Run.Resp->SetStringField(TEXT("assetPath"), Run.AssetPath);
    Run.Resp->SetStringField(TEXT("message"), Message);
    McpUndoLedger::Describe(Run.RequestId, Run.Resp);
    McpChangeJournal::AddChangedPackages(Run.RequestId, Run.Resp);
    Self.SendAutomationResponse(Run.Socket, Run.RequestId, false, Message, Run.Resp, Code);
}
} // namespace

void ProveLater(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, bool bCompile, UMetaSoundSource& Sound,
                McpSweeteners::FSpec&& Spec, const McpSweeteners::FWritten& Written, const TArray<FEmitter>& Placed, double AuditSeconds, double Hours, const TSharedPtr<FJsonObject>& Resp)
{
    const TSharedRef<FRun> Run = MakeShared<FRun>();
    Run->Self = Self;
    Run->RequestId = RequestId;
    Run->Action = Action;
    Run->AssetPath = Sound.GetPathName();
    Run->Socket = Socket;
    Run->Resp = Resp;
    Run->bCompile = bCompile;
    Run->Spec = MoveTemp(Spec);
    Run->Written = Written;
    Run->Hours = Hours;
    Run->Emitters = Placed.Num();
    TArray<McpMetaSoundRender::FJob> Jobs;
    FString Error, Code = TEXT("RENDER_FAILED");
    const McpMetaSoundRender::FDone Done = [Run](TArray<McpMetaSoundRender::FRendered>&& Rendered, const FString& Failed)
    {
        if (!Failed.IsEmpty())
        {
            McpAudioHandlers::McpAudioLatentReply(Run->Self, Run->RequestId, Run->Action, [Run, Failed](UEngineWireSubsystem& Owner) { Fail(Owner, *Run, Failed, TEXT("RENDER_FAILED")); });
            return;
        }
        Run->Out = MoveTemp(Rendered);
        Async(EAsyncExecution::ThreadPool, [Run]()
        {
            EndProve(Run->Spec, Run->Written, Run->Hours, Run->Proving, MoveTemp(Run->Out));
            AsyncTask(ENamedThreads::GameThread, [Run]()
            {
                McpAudioHandlers::McpAudioLatentReply(Run->Self, Run->RequestId, Run->Action, [Run](UEngineWireSubsystem& Owner) { Reply(Owner, *Run); });
            });
        });
    };
    if (!BeginProve(Sound, Run->Spec, Run->Written, Placed, AuditSeconds, Run->Proving, Jobs, Error, Code) || !McpMetaSoundRender::Start(MoveTemp(Jobs), Done, Error))
    {
        for (const McpMetaSoundRender::FJob& Job : Jobs)
        {
            if (Job.bDiscard && Job.Sound)
            {
                Job.Sound->MarkAsGarbage(); // a one-shot's probe made before the proof stopped
            }
        }
        if (bCompile)
        {
            McpChangeWatch::AddWarnings(RequestId, Resp);
            McpValidateDelta::AddWarnings(RequestId, Resp);
        }
        Fail(*Self, *Run, Error, Code);
        return;
    }
    if (bCompile)
    {
        McpChangeWatch::AddWarnings(RequestId, Resp);
        McpValidateDelta::AddWarnings(RequestId, Resp);
        McpUndoLedger::Park(RequestId);
    }
}
} // namespace McpSweetenerSteps
#endif
