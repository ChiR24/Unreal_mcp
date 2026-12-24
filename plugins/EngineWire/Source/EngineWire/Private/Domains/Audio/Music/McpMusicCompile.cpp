// Copyright (c) 2025 EngineWire Contributors

// compile_adaptive_music and audit_adaptive_music once the score is planned: the proof's renders run from the core ticker
// (McpMetaSoundRender), so the game thread is free while the graphs build, and the model check and the audit of what
// they played are worked out on a worker (Measure reads only what the run owns, as the sweeteners' proof does); the
// call answers once that is in, in its request's brackets (McpAudioLatentReply). A compile renders the score written
// into a probe with the asset's rates and writes the asset in its last step only, once its proof passed, as
// generate_dungeon builds what it solved: a proof that cannot run, or fails, leaves the asset as it was, and no step is
// ever taken back after the handler returned.

#include "Domains/Audio/Music/McpMusicSteps.h"

#if MCP_HAS_MUSIC_GRAPH
#include "Async/Async.h"
#include "Core/Compatibility/McpCompiledFeatures.h"
#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Modal/McpAudioGuards.h"
#include "Domains/Audio/Outputs/McpAudioOutputs.h"
#include "Foundation/McpScopedEditorTransaction.h"

// compile, audit and play_adaptive_music and set_music_state write, read and play the score with the MetaSound
// document builder: a build without it reads them unavailable (their records' availability.compiled).
MCP_COMPILED_FEATURE(MUSIC_GRAPH)

namespace McpMusicSteps
{
namespace
{
// The owner a compile writes into its MetaSound (McpAudioOutputs), keyed on the score's first stem: a recompile rewrites
// an asset only this compiler made for a score that starts with the same Sound Wave, and one made by hand, by another
// compiler or for another score at assetPath is refused (ASSET_EXISTS). Two scores whose first stems share a name (the
// same default assetPath) never take each other's MetaSound.
FString MusicOwner(const McpMusicScore::FScore& Score)
{
    return McpAudioOutputs::OwnerOf(TEXT("compile_adaptive_music"), *Score.Stems[0].Wave);
}

// What the worker reads and writes: the proof (the score, the graph as it began, the requests), the renders with their
// share of the budget (kept as long as the run: its stems keep samples moved out of them), and what they measured. It
// holds no object the engine collects, so it may be let go on any thread.
struct FMeasured
{
    FProving Proving;
    TSharedPtr<McpMetaSoundRender::FOutput, ESPMode::ThreadSafe> Out;
    FPlayed Played;
    FString Short; // a render that came back short
    bool bMeasured = false;
};

struct FRun
{
    TWeakObjectPtr<UEngineWireSubsystem> Self;
    FString RequestId, Action, AssetPath;
    TSharedPtr<FMcpBridgeWebSocket> Socket;
    TSharedPtr<FJsonObject> Payload, Resp;
    bool bCompile = false;
    TSharedRef<FMeasured, ESPMode::ThreadSafe> Measured = MakeShared<FMeasured, ESPMode::ThreadSafe>();
    TStrongObjectPtr<UMetaSoundSource> Sound; // what renders: the probe (a compile) or the asset (an audit)
    TArray<FHeldStem> Stems;                  // the stems the renders play and a compile writes, held to the reply
    FString Untouched; // what a refusal before the write says of the asset
};

void Reply(UEngineWireSubsystem& Self, FRun& Run, const UMetaSoundSource& Sound)
{
    const McpMusicScore::FScore& Score = Run.Measured->Proving.Score;
    const FPlayed& Played = Run.Measured->Played;
    Run.Resp->SetObjectField(Run.bCompile ? TEXT("proof") : TEXT("audit"), ProofJson(Played));
    Run.Resp->SetStringField(TEXT("assetPath"), Sound.GetPathName());
    Run.Resp->SetStringField(TEXT("stateInput"), TEXT("State"));
    const FString Message = FString::Printf(TEXT("%s: %d stems, %d states, %.3f BPM, changes on %d-beat quanta; %s %s %s."), *Sound.GetPathName(), Score.Stems.Num(), Score.States.Num(),
                                            Score.Bpm(), Score.QuantumBeats, Run.bCompile ? TEXT("proof") : TEXT("audit"), ProofVerdict(Played), *MissedText(Played));
    Run.Resp->SetStringField(TEXT("message"), Message);
    Self.SendAutomationResponse(Run.Socket, Run.RequestId, true, Message, Run.Resp);
}

// The compile's last step, once its proof is in: a score whose proof fails is not written (PROOF_FAILED, the proof in
// the reply), nor one whose stems changed meanwhile; else the score is written into the asset, which must read back
// as the graph proven at the rates proven (StillProved), its timing kept (in its package metadata), and saved. A write,
// read-back or save that fails puts the asset back as it was before the call, its kept timing too (one it made is
// deleted), whatever undo holds.
void Write(UEngineWireSubsystem& Self, FRun& Run)
{
    const FProving& Proving = Run.Measured->Proving;
    const FPlayed& Played = Run.Measured->Played;
    const int32 Failed = Played.Model.Failed + Played.Audit.Checked.Failed;
    if (Failed > 0)
    {
        Run.Resp->SetObjectField(TEXT("proof"), ProofJson(Played));
        const FString Message = FString::Printf(TEXT("The score's proof fails %s, so it was not written.%s"), *MissedText(Played), *Run.Untouched);
        Run.Resp->SetStringField(TEXT("message"), Message);
        Self.SendAutomationResponse(Run.Socket, Run.RequestId, false, Message, Run.Resp, TEXT("PROOF_FAILED"));
        return;
    }
    const FString Folder = FPackageName::GetLongPackagePath(Run.AssetPath), Name = FPackageName::GetShortName(Run.AssetPath);
    FString Error, Code;
    // Checked again: edits made to the asset while the proof played would be saved with the write (or lost if it is put
    // back), and an asset made there meanwhile is not this compile's.
    McpAudioOutputs::FOutputs Outputs(MusicOwner(Run.Measured->Proving.Score));
    if (!SameStems(Run.Stems, Error, Code) || !Outputs.Check(Folder, Name, UMetaSoundSource::StaticClass(), Error, Code))
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error + Run.Untouched, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
        return;
    }
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Adaptive Music")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    UMetaSoundSource* Sound = Outputs.Take<UMetaSoundSource>(Folder, Name, Error, Code);
    if (!Sound)
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
        return;
    }
    if (Outputs.Created(*Sound))
    {
        TScriptInterface<IMetaSoundDocumentInterface> Document(Sound);
        FMetaSoundFrontendDocumentBuilder Builder(Document);
        Builder.InitDocument();
        FAssetRegistryModule::AssetCreated(Sound);
    }
    Code = TEXT("WRITE_FAILED");
    if (!Outputs.Write(*Sound, [&]() { return McpMusicGraph::Write(*Sound, Proving.Score, Error); }) || !StillProved(*Sound, Proving, true, Error, Code))
    {
        const FString Undone = McpAcousticPlace::TakeBack(Transaction, Outputs);
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error + Undone, Code);
        return;
    }
    KeepTiming(*Sound, Run.Payload, Proving.Score);
    if (!Outputs.Save(Error))
    {
        const FString Undone = McpAcousticPlace::TakeBack(Transaction, Outputs);
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error + Undone, TEXT("SAVE_FAILED"));
        return;
    }
    Outputs.Keep();
    Transaction.DescribeInto(Run.Resp);
    Reply(Self, Run, *Sound);
}

// Once measured, in the request's brackets: a render cut short refused, a compile's last step, or an audit answered
// for the asset and the stems as they still are.
void Finish(UEngineWireSubsystem& Self, FRun& Run)
{
    FString Error, Code;
    if (!Run.Measured->bMeasured)
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, Run.Measured->Short + Run.Untouched, TEXT("RENDER_FAILED"));
        return;
    }
    if (Run.bCompile)
    {
        Write(Self, Run);
        return;
    }
    UMetaSoundSource* Sound = Run.Sound.Get();
    if (!IsValid(Sound))
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, FString::Printf(TEXT("%s was deleted while it played."), *Run.AssetPath), TEXT("ASSET_NOT_FOUND"));
        return;
    }
    if (!SameStems(Run.Stems, Error, Code) || !StillProved(*Sound, Run.Measured->Proving, false, Error, Code))
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error, Code);
        return;
    }
    Reply(Self, Run, *Sound);
}

// The renders are in (or one failed): a compile's probe let go, the proof measured on a worker over what the run owns,
// and the answer given back on the game thread, in the request's brackets. The continuation that holds the run (and
// the objects it keeps) is moved to the game thread before the worker lets go of anything, so none of them goes there.
void Proved(const TSharedRef<FRun>& Run, const McpMetaSoundRender::FOutputRef& Output, const FString& Failed)
{
    if (Run->bCompile && Run->Sound)
    {
        Run->Sound->MarkAsGarbage();
        Run->Sound.Reset();
    }
    if (!Failed.IsEmpty())
    {
        // The render's own code: PATH_NOT_PERMITTED for a batch whose turn found it reaching what the caller may not.
        const FString Code = Output->Code.IsEmpty() ? FString(TEXT("RENDER_FAILED")) : Output->Code;
        McpAudioHandlers::McpAudioLatentReply(Run->Self, Run->RequestId, Run->Action, [Run, Failed, Code](UEngineWireSubsystem& Self)
        { Self.SendAutomationError(Run->Socket, Run->RequestId, Failed + Run->Untouched, Code); });
        return;
    }
    const TSharedRef<FMeasured, ESPMode::ThreadSafe> Measured = Run->Measured;
    Measured->Out = Output;
    TUniqueFunction<void()> Then = [Run]()
    { McpAudioHandlers::McpAudioLatentReply(Run->Self, Run->RequestId, Run->Action, [Run](UEngineWireSubsystem& Self) { Finish(Self, *Run); }); };
    Async(EAsyncExecution::ThreadPool, [Measured, Then = MoveTemp(Then)]() mutable
    {
        Measured->bMeasured = Measure(Measured->Proving, MoveTemp(Measured->Out->Rendered), Measured->Played, Measured->Short);
        AsyncTask(ENamedThreads::GameThread, MoveTemp(Then));
    });
}
} // namespace

void ProveLater(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, bool bCompile, const FString& AssetPath,
                const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Resp, McpMusicScore::FScore&& Score)
{
    const FString Name = FPackageName::GetShortName(AssetPath);
    FString Error, Code;
    UMetaSoundSource* Existing = LoadObject<UMetaSoundSource>(nullptr, *(AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    // Refused before anything plays: engine content, the caller's paths, another kind of asset there, a MetaSound this
    // compiler did not make (ASSET_EXISTS), unsaved changes (UNSAVED_CHANGES).
    if (bCompile && !McpAudioOutputs::FOutputs(MusicOwner(Score)).Check(FPackageName::GetLongPackagePath(AssetPath), Name, UMetaSoundSource::StaticClass(), Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
        return;
    }
    if (!bCompile && !Existing)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No MetaSound source at %s."), *AssetPath), TEXT("ASSET_NOT_FOUND"));
        return;
    }
    // An audit plays the asset: the source a redirector at assetPath leads to, and every Sound Wave its graph plays,
    // must be the caller's to read.
    if (!bCompile && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Existing))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The MetaSound at %s is outside this caller's paths. Nothing was played."), *AssetPath), TEXT("PATH_NOT_PERMITTED"));
        return;
    }
    if (!bCompile && !McpAudioGuards::PermitsPlaying(McpMusicGraph::Job(*Existing, Score.SampleRate, 1, TArray<McpMusicCheck::FRequest>()), Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
        return;
    }
    const TSharedRef<FRun> Run = MakeShared<FRun>();
    Run->Self = Self;
    Run->RequestId = RequestId;
    Run->Action = Action;
    Run->AssetPath = AssetPath;
    Run->Socket = Socket;
    Run->Payload = Payload;
    Run->Resp = Resp;
    Run->bCompile = bCompile;
    FProving& Proving = Run->Measured->Proving;
    Proving.Score = MoveTemp(Score);
    // The stems are held from here to the reply (the renders name them, and a compile writes them), and checked to be the
    // ones planned before the reply describes them (SameStems).
    Run->Stems = HoldStems(Proving.Score);
    if (bCompile)
    {
        Run->Untouched = Existing ? FString::Printf(TEXT(" %s was left as it was."), *Existing->GetPathName()) : FString(TEXT(" Nothing was created."));
        Run->Sound.Reset(McpMetaSoundRender::MakeProbe(TEXT("AdaptiveMusicProbe"), Existing));
        if (!McpMusicGraph::Write(*Run->Sound, Proving.Score, Error))
        {
            Run->Sound->MarkAsGarbage();
            Self->SendAutomationError(Socket, RequestId, Error + Run->Untouched, TEXT("WRITE_FAILED"));
            return;
        }
    }
    else
    {
        Run->Sound.Reset(Existing);
    }
    // Refused before anything plays: a compile's crossfade that would not end a block before the next change can land,
    // and a proof whose last change and its fade the longest render cannot hold.
    if (!McpMusicCheck::Provable(Proving.Score, McpMetaSoundRender::RatesOf(*Run->Sound, Proving.Score.SampleRate).BlockFrames, bCompile, Error))
    {
        if (bCompile)
        {
            Run->Sound->MarkAsGarbage();
        }
        Self->SendAutomationError(Socket, RequestId, Error + Run->Untouched, TEXT("INVALID_ARGUMENT"));
        return;
    }
    TArray<McpMetaSoundRender::FJob> Jobs;
    const McpMetaSoundRender::FDone Done = [Run](const McpMetaSoundRender::FOutputRef& Output, const FString& Failed) { Proved(Run, Output, Failed); };
    if (!BeginProve(*Run->Sound, Proving, Jobs, Error, Code) || !McpMetaSoundRender::Start(MoveTemp(Jobs), Done, McpMetaSoundRender::CallerNow(), Error, Code))
    {
        for (const McpMetaSoundRender::FJob& Job : Jobs)
        {
            if (Job.bDiscard && Job.Sound)
            {
                Job.Sound->MarkAsGarbage(); // a stem's probe made before the proof stopped
            }
        }
        if (bCompile)
        {
            Run->Sound->MarkAsGarbage();
        }
        Self->SendAutomationError(Socket, RequestId, Error + Run->Untouched, Code);
    }
}
} // namespace McpMusicSteps
#endif
