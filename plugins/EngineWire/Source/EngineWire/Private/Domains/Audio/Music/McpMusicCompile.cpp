// Copyright (c) 2025 EngineWire Contributors

// compile_adaptive_music and audit_adaptive_music once the score is planned: the proof's renders run from the core ticker
// (McpMetaSoundRender), so the game thread is free while the graphs build, and the call answers once they are in, in its
// request's brackets (McpAudioLatentReply). A compile renders the score written into a probe with the asset's rates and
// writes the asset in its last step only, as generate_dungeon builds what it solved: a proof that cannot run leaves the
// asset as it was, and no step is ever taken back after the handler returned.

#include "Domains/Audio/Music/McpMusicSteps.h"

#if MCP_HAS_MUSIC_GRAPH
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
// The owner a compile writes into its MetaSound (McpAudioOutputs): a recompile rewrites an asset only this compiler
// made, and one made by hand or by another compiler at assetPath is refused (ASSET_EXISTS).
const TCHAR* const MusicOwner = TEXT("compile_adaptive_music");

struct FRun
{
    TWeakObjectPtr<UEngineWireSubsystem> Self;
    FString RequestId, Action, AssetPath;
    TSharedPtr<FMcpBridgeWebSocket> Socket;
    TSharedPtr<FJsonObject> Payload, Resp;
    bool bCompile = false;
    FProving Proving;
    TStrongObjectPtr<UMetaSoundSource> Sound; // what renders: the probe (a compile) or the asset (an audit)
    TSharedPtr<McpMetaSoundRender::FOutput, ESPMode::ThreadSafe> Out; // the renders and their share of the budget, kept as long as
                                                                      // the run (its stems keep samples moved out of them)
    FString Untouched; // what a refusal before the write says of the asset
};

void Reply(UEngineWireSubsystem& Self, FRun& Run, const UMetaSoundSource& Sound, const FPlayed& Played)
{
    const McpMusicScore::FScore& Score = Run.Proving.Score;
    const int32 Failed = Played.Model.Failed + Played.Audit.Checked.Failed;
    Run.Resp->SetObjectField(Run.bCompile ? TEXT("proof") : TEXT("audit"), ProofJson(Played));
    Run.Resp->SetStringField(TEXT("assetPath"), Sound.GetPathName());
    Run.Resp->SetStringField(TEXT("stateInput"), TEXT("State"));
    const FString Message = FString::Printf(TEXT("%s: %d stems, %d states, %.3f BPM, changes on %d-beat quanta; %s %s (%d rules missed)."), *Sound.GetPathName(), Score.Stems.Num(),
                                            Score.States.Num(), Score.Bpm(), Score.QuantumBeats, Run.bCompile ? TEXT("proof") : TEXT("audit"), Failed == 0 ? TEXT("pass") : TEXT("fail"), Failed);
    Run.Resp->SetStringField(TEXT("message"), Message);
    Self.SendAutomationResponse(Run.Socket, Run.RequestId, true, Message, Run.Resp);
}

// The compile's last step: the score written into the asset, the model checked on the asset read back, its timing kept
// (in its package metadata), and saved. A write, a proof or a save that fails here puts the asset back as it was before
// the call, its kept timing too (one it made is deleted), whatever undo holds: a score whose proof fails is not kept
// (PROOF_FAILED, the proof in the reply).
void Write(UEngineWireSubsystem& Self, FRun& Run)
{
    const FString Folder = FPackageName::GetLongPackagePath(Run.AssetPath), Name = FPackageName::GetShortName(Run.AssetPath);
    FString Error, Code;
    // Checked again: edits made to the asset while the proof played would be saved with the write (or lost if it is put
    // back), and an asset made there meanwhile is not this compile's.
    McpAudioOutputs::FOutputs Outputs(MusicOwner);
    if (!Outputs.Check(Folder, Name, UMetaSoundSource::StaticClass(), Error, Code))
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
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
    FPlayed Played;
    const bool bWritten = McpMusicGraph::Write(*Sound, Run.Proving.Score, Error);
    if (!bWritten || !EndProve(*Sound, Run.Proving, MoveTemp(Run.Out->Rendered), Played, Error))
    {
        const FString Undone = McpAcousticPlace::TakeBack(Transaction, Outputs);
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error + Undone, bWritten ? TEXT("RENDER_FAILED") : TEXT("WRITE_FAILED"));
        return;
    }
    const int32 Failed = Played.Model.Failed + Played.Audit.Checked.Failed;
    if (Failed > 0)
    {
        const FString Undone = McpAcousticPlace::TakeBack(Transaction, Outputs);
        Run.Resp->SetObjectField(TEXT("proof"), ProofJson(Played));
        const FString Message = FString::Printf(TEXT("The score's proof fails (%d rules missed), so it was not kept.%s"), Failed, *Undone);
        Run.Resp->SetStringField(TEXT("message"), Message);
        Self.SendAutomationResponse(Run.Socket, Run.RequestId, false, Message, Run.Resp, TEXT("PROOF_FAILED"));
        return;
    }
    KeepTiming(*Sound, Run.Payload, Run.Proving.Score);
    if (!Outputs.Save(Error))
    {
        const FString Undone = McpAcousticPlace::TakeBack(Transaction, Outputs);
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error + Undone, TEXT("SAVE_FAILED"));
        return;
    }
    Outputs.Keep();
    Transaction.DescribeInto(Run.Resp);
    Reply(Self, Run, *Sound, Played);
}

// The renders are in (or one failed): the probe let go, and the answer given in the request's brackets.
void Proved(const TSharedRef<FRun>& Run, const McpMetaSoundRender::FOutputRef& Output, const FString& Failed)
{
    Run->Out = Output;
    if (Run->bCompile && Run->Sound)
    {
        Run->Sound->MarkAsGarbage();
        Run->Sound.Reset();
    }
    McpAudioHandlers::McpAudioLatentReply(Run->Self, Run->RequestId, Run->Action, [Run, Failed](UEngineWireSubsystem& Self)
    {
        if (!Failed.IsEmpty())
        {
            Self.SendAutomationError(Run->Socket, Run->RequestId, Failed + Run->Untouched, TEXT("RENDER_FAILED"));
            return;
        }
        if (Run->bCompile)
        {
            Write(Self, *Run);
            return;
        }
        UMetaSoundSource* Sound = Run->Sound.Get();
        FPlayed Played;
        FString Error;
        if (!IsValid(Sound))
        {
            Self.SendAutomationError(Run->Socket, Run->RequestId, FString::Printf(TEXT("%s was deleted while it played."), *Run->AssetPath), TEXT("ASSET_NOT_FOUND"));
            return;
        }
        if (!EndProve(*Sound, Run->Proving, MoveTemp(Run->Out->Rendered), Played, Error))
        {
            Self.SendAutomationError(Run->Socket, Run->RequestId, Error, TEXT("RENDER_FAILED"));
            return;
        }
        Reply(Self, *Run, *Sound, Played);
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
    if (bCompile && !McpAudioOutputs::FOutputs(MusicOwner).Check(FPackageName::GetLongPackagePath(AssetPath), Name, UMetaSoundSource::StaticClass(), Error, Code))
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
    Run->Proving.Score = MoveTemp(Score);
    if (bCompile)
    {
        Run->Untouched = Existing ? FString::Printf(TEXT(" %s was left as it was."), *Existing->GetPathName()) : FString(TEXT(" Nothing was created."));
        Run->Sound.Reset(McpMetaSoundRender::MakeProbe(TEXT("AdaptiveMusicProbe"), Existing));
        if (!McpMusicGraph::Write(*Run->Sound, Run->Proving.Score, Error))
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
    if (!McpMusicCheck::Provable(Run->Proving.Score, McpMetaSoundRender::RatesOf(*Run->Sound, Run->Proving.Score.SampleRate).BlockFrames, bCompile, Error))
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
    Code = TEXT("RENDER_FAILED");
    if (!BeginProve(*Run->Sound, Run->Proving, Jobs, Error) || !McpMetaSoundRender::Start(MoveTemp(Jobs), Done, McpMetaSoundRender::CallerNow(), Error, Code))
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
