// Copyright (c) 2025 EngineWire Contributors

// compile_sweeteners and audit_sweeteners once the graph is read back: the proof's renders run from the core ticker
// (McpMetaSoundRender), so the game thread is free while the graphs build, and what they are heard to hold, with the
// hours of replayed ticks the statistics read, is worked out on a worker (EndProve reads only what the run owns); the
// call answers once that is in, in its request's brackets (McpAudioLatentReply). A compile renders the graph written
// into a probe with the asset's rates at the seeds its emitters will set, and writes the asset and places the emitters
// in its last step only (WriteAndPlace), as compile_impact_sound and compile_adaptive_music write theirs: a proof that
// cannot render leaves the asset and the level as they were, and no step is taken back after the handler returned.

#include "Domains/Audio/Soundscape/McpSweetenerSteps.h"

#if MCP_HAS_SWEETENERS
#include "Core/Compatibility/McpCompiledFeatures.h"
#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Music/McpMusicSteps.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Sound/SoundWave.h"

// compile, audit and play_sweeteners write, read and play the graph with the MetaSound document builder and its
// Random Get: a build without them reads the three unavailable (their records' availability.compiled).
MCP_COMPILED_FEATURE(SWEETENERS)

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
    TSharedPtr<McpMetaSoundRender::FOutput, ESPMode::ThreadSafe> Out; // the renders and their share of the budget, kept as long as
                                                                      // the run (its one-shots keep samples moved out of them)
    double Hours = 1.0;
    int32 Emitters = 0;
    TStrongObjectPtr<UMetaSoundSource> Probe; // a compile's: what renders, let go once the renders end
    TArray<FHeldWave> Waves;                  // a compile's: the one-shots of its spec, by index
    FPlan Plan;                               // a compile's: what its last step writes and places
    FString Short;                            // a render that held fewer frames than asked (EndProve)
    bool bHeard = false;                      // the proof's renders were heard as the spec asks (EndProve)
};

TSharedRef<FRun> MakeRun(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, McpSweeteners::FSpec&& Spec,
                         const McpSweeteners::FWritten& Written, double Hours, const TSharedPtr<FJsonObject>& Resp)
{
    const TSharedRef<FRun> Run = MakeShared<FRun>();
    Run->Self = Self;
    Run->RequestId = RequestId;
    Run->Action = Action;
    Run->Socket = Socket;
    Run->Resp = Resp;
    Run->Spec = MoveTemp(Spec);
    Run->Written = Written;
    Run->Hours = Hours;
    return Run;
}

void Reply(UEngineWireSubsystem& Self, FRun& Run)
{
    const FProof& Proof = Run.Proving.Proof;
    Run.Resp->SetObjectField(Run.bCompile ? TEXT("proof") : TEXT("audit"), ProofJson(Proof));
    Run.Resp->SetStringField(TEXT("assetPath"), Run.AssetPath);
    Run.Resp->SetStringField(TEXT("seedInput"), McpSweeteners::SeedInput.ToString());
    Run.Resp->SetNumberField(TEXT("probability"), McpMusicSteps::Round(Run.Written.Probability, 1e-7));
    Run.Resp->SetNumberField(TEXT("tickSeconds"), McpMusicSteps::Round(Run.Written.PeriodS, 1e-6));
    const FString Message = FString::Printf(TEXT("%s: %d one-shots, %.2f a minute on a %.3f s tick, %d emitters; %s %s (%d rules missed%s)."), *Run.AssetPath, Run.Spec.Sounds.Num(),
                                            Run.Spec.RatePerMinute, Run.Spec.PeriodS, Run.Emitters, Run.bCompile ? TEXT("proof") : TEXT("audit"), Verdict(Proof), Proof.Failed,
                                            Proof.Inconclusive ? *FString::Printf(TEXT(", %d not measured"), Proof.Inconclusive) : TEXT(""));
    Run.Resp->SetStringField(TEXT("message"), Message);
    Self.SendAutomationResponse(Run.Socket, Run.RequestId, true, Message, Run.Resp);
}

// A proof that could not render or be read. Nothing was written or placed: a compile's refusal says so of its asset and
// the level (Plan.Untouched).
void Fail(UEngineWireSubsystem& Self, FRun& Run, const FString& Why, const FString& Code)
{
    Self.SendAutomationError(Run.Socket, Run.RequestId, Why + Run.Plan.Untouched, Code);
}

// The compile's last step once its proof is in: in the level it was asked of, the asset written and the emitters placed
// (WriteAndPlace), and the proof answered for them. A refusal there leaves the asset and the level as they were.
void Finish(UEngineWireSubsystem& Self, FRun& Run)
{
    UWorld* World = McpAudioHandlers::McpAudioOwnLevelOrReply(&Self, Run.Socket, Run.RequestId);
    if (!World)
    {
        return;
    }
    FString Error, Code;
    if (World != Run.Plan.World.Get())
    {
        Fail(Self, Run, TEXT("The editor level changed while the proof rendered."), TEXT("NO_WORLD"));
        return;
    }
    // The emitters go to the level that was current when the call came: another made current meanwhile (a sublevel of
    // the same world), or that one unloaded, refuses the step before anything is written.
    if (!Run.Plan.Level.IsValid() || World->GetCurrentLevel() != Run.Plan.Level.Get())
    {
        Fail(Self, Run, TEXT("The current level changed (or unloaded) while the proof rendered: the emitters would go to another level."), TEXT("NO_WORLD"));
        return;
    }
    if (!SameWaves(Run.Waves, Error, Code))
    {
        Fail(Self, Run, Error, Code);
        return;
    }
    const UMetaSoundSource* Sound = WriteAndPlace(*World, Run.Plan, Run.Spec, Run.Proving.Proof, Run.Resp, Error, Code);
    if (!Sound)
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error, Code);
        return;
    }
    Run.AssetPath = Sound->GetOutermost()->GetName(); // the package path, which audit and play take back
    Reply(Self, Run);
}

// The proof's renders started from the core ticker; a compile's probe is let go once they end, and its one-shots read
// as they were proven (their own holds keep them until its last step).
void Prove(const TSharedRef<FRun>& Run, UMetaSoundSource& Sound, const TArray<int32>& Seeds, double AuditSeconds)
{
    TArray<McpMetaSoundRender::FJob> Jobs;
    FString Error, Code = TEXT("RENDER_FAILED");
    const McpMetaSoundRender::FDone Done = [Run](const McpMetaSoundRender::FOutputRef& Output, const FString& Failed)
    {
        if (Run->Probe)
        {
            Run->Probe->MarkAsGarbage();
            Run->Probe.Reset();
        }
        Proven(Run->Waves);
        if (!Failed.IsEmpty())
        {
            // The render's own code: PATH_NOT_PERMITTED for a batch whose turn found it reaching what the caller may not.
            const FString FailCode = Output->Code.IsEmpty() ? FString(TEXT("RENDER_FAILED")) : Output->Code;
            McpAudioHandlers::McpAudioLatentReply(Run->Self, Run->RequestId, Run->Action, [Run, Failed, FailCode](UEngineWireSubsystem& Owner) { Fail(Owner, *Run, Failed, FailCode); });
            return;
        }
        Run->Out = Output;
        // Read on a worker; the run and its holds on the one-shots are let go on the game thread.
        McpAudioHandlers::McpAudioOnWorkerThenGame(Run, [](FRun& R) { R.bHeard = EndProve(R.Spec, R.Written, R.Hours, R.Proving, MoveTemp(R.Out->Rendered), R.Short); },
                                                   [](const TSharedRef<FRun>& R)
                                                   {
                                                       McpAudioHandlers::McpAudioLatentReply(R->Self, R->RequestId, R->Action, [R](UEngineWireSubsystem& Owner)
                                                       {
                                                           if (!R->bHeard)
                                                           {
                                                               Fail(Owner, *R, R->Short, TEXT("RENDER_FAILED"));
                                                               return;
                                                           }
                                                           if (R->bCompile)
                                                           {
                                                               Finish(Owner, *R);
                                                               return;
                                                           }
                                                           Reply(Owner, *R);
                                                       });
                                                   });
    };
    if (!BeginProve(Sound, Run->Spec, Run->Written, Seeds, AuditSeconds, Run->Proving, Jobs, Error, Code) ||
        !McpMetaSoundRender::Start(MoveTemp(Jobs), Done, McpMetaSoundRender::CallerNow(), Error, Code))
    {
        for (const McpMetaSoundRender::FJob& Job : Jobs)
        {
            if (Job.bDiscard && Job.Sound)
            {
                Job.Sound->MarkAsGarbage(); // a one-shot's probe made before the proof stopped
            }
        }
        if (Run->Probe)
        {
            Run->Probe->MarkAsGarbage();
            Run->Probe.Reset();
        }
        if (UEngineWireSubsystem* Owner = Run->Self.Get())
        {
            Fail(*Owner, *Run, Error, Code);
        }
    }
}
} // namespace

TArray<FHeldWave> HoldWaves(const McpSweeteners::FSpec& Spec)
{
    TArray<FHeldWave> Out;
    for (const McpMusicScore::FStem& Each : Spec.Sounds)
    {
        FHeldWave& Held = Out.AddDefaulted_GetRef();
        Held.Wave.Reset(Each.Wave);
        Held.Path = Each.Wave ? Each.Wave->GetPathName() : Each.Path;
    }
    return Out;
}

void Proven(TArray<FHeldWave>& Waves)
{
    for (FHeldWave& Each : Waves)
    {
        Each.Data = IsValid(Each.Wave.Get()) ? Each.Wave->CompressedDataGuid : FGuid();
    }
}

bool SameWaves(const TArray<FHeldWave>& Waves, FString& OutError, FString& OutCode)
{
    for (const FHeldWave& Each : Waves)
    {
        const USoundWave* Now = FindObject<USoundWave>(nullptr, *Each.Path);
        const bool bGone = !IsValid(Now), bOther = !bGone && Now != Each.Wave.Get();
        if (bGone || bOther || Now->CompressedDataGuid != Each.Data)
        {
            OutError = FString::Printf(TEXT("%s was %s while the proof rendered: the proof no longer describes it. Compile again."), *Each.Path,
                                       bGone ? TEXT("deleted") : bOther ? TEXT("reloaded or replaced") : TEXT("reimported or changed"));
            OutCode = bGone ? TEXT("ASSET_NOT_FOUND") : TEXT("RENDER_FAILED");
            return false;
        }
    }
    return true;
}

const TCHAR* Verdict(const FProof& Proof) { return Proof.Failed ? TEXT("fail") : Proof.Inconclusive ? TEXT("inconclusive") : TEXT("pass"); }

namespace
{
// The rules as the reply lists them, each one not measured flagged inconclusive.
TArray<TSharedPtr<FJsonValue>> RulesJson(const McpSweeteners::FRules& Rules)
{
    TArray<TSharedPtr<FJsonValue>> Out = McpMusicSteps::RulesJson(Rules.Rules);
    for (const int32 Index : Rules.Unmeasured)
    {
        Out[Index]->AsObject()->SetBoolField(TEXT("inconclusive"), true);
    }
    return Out;
}
} // namespace

TSharedPtr<FJsonObject> ProofJson(const FProof& Proof)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetBoolField(TEXT("pass"), Proof.Failed == 0 && Proof.Inconclusive == 0);
    Out->SetStringField(TEXT("verdict"), Verdict(Proof));
    Out->SetNumberField(TEXT("rulesMissed"), Proof.Failed);
    Out->SetNumberField(TEXT("inconclusive"), Proof.Inconclusive);
    Out->SetNumberField(TEXT("blockFrames"), Proof.Block);
    Out->SetArrayField(TEXT("graph"), McpMusicSteps::RulesJson(Proof.Graph.Rules));
    TArray<TSharedPtr<FJsonValue>> Heard;
    for (const McpSweeteners::FHeard& Each : Proof.Heard)
    {
        TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetNumberField(TEXT("events"), Each.Events);
        J->SetNumberField(TEXT("identified"), Each.Identified);
        J->SetNumberField(TEXT("ambiguous"), Each.Ambiguous);
        J->SetNumberField(TEXT("worstOffsetFrames"), Each.WorstOffsetFrames);
        J->SetNumberField(TEXT("worstGainError"), McpMusicSteps::Round(Each.WorstGainError, 1e-6));
        J->SetNumberField(TEXT("residualShare"), McpMusicSteps::Round(Each.ResidualShare, 1e-8));
        J->SetNumberField(TEXT("peakDb"), McpMusicSteps::Round(Each.PeakDb, 0.01));
        J->SetNumberField(TEXT("untimed"), Each.Untimed);
        J->SetArrayField(TEXT("rules"), RulesJson(Each.Checked));
        Heard.Add(MakeShared<FJsonValueObject>(J));
    }
    Out->SetArrayField(TEXT("heard"), Heard);
    Out->SetArrayField(TEXT("statistics"), RulesJson(Proof.Statistics));
    Out->SetArrayField(TEXT("emitters"), McpMusicSteps::RulesJson(Proof.Emitters.Rules));
    return Out;
}
void AuditLater(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, UMetaSoundSource& Sound, McpSweeteners::FSpec&& Spec,
                const McpSweeteners::FWritten& Written, const TArray<FEmitter>& Placed, double AuditSeconds, double Hours, const TSharedPtr<FJsonObject>& Resp)
{
    const TSharedRef<FRun> Run = MakeRun(Self, RequestId, Socket, Action, MoveTemp(Spec), Written, Hours, Resp);
    Run->AssetPath = Sound.GetOutermost()->GetName();
    Run->Emitters = Placed.Num();
    const TArray<int32> Seeds = CheckEmitters(Sound, Placed, Run->Proving.Proof);
    Prove(Run, Sound, Seeds, AuditSeconds);
}

void CompileLater(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, UMetaSoundSource& Probe, McpSweeteners::FSpec&& Spec,
                  const McpSweeteners::FWritten& Written, FPlan&& Plan, double AuditSeconds, double Hours, const TSharedPtr<FJsonObject>& Resp)
{
    const TSharedRef<FRun> Run = MakeRun(Self, RequestId, Socket, Action, MoveTemp(Spec), Written, Hours, Resp);
    Run->bCompile = true;
    Run->Probe.Reset(&Probe);
    Run->Waves = HoldWaves(Run->Spec);
    Run->Plan = MoveTemp(Plan);
    Run->Emitters = Run->Plan.At.Num();
    Prove(Run, Probe, Run->Plan.Seeds, AuditSeconds);
}
} // namespace McpSweetenerSteps
#endif
