// Copyright (c) 2025 EngineWire Contributors

// compile_impact_sound and audit_impact_sound once the modes are solved: the MetaSound played offline from the core
// ticker (McpMetaSoundRender), so the game thread is free while its graph builds, and the reply sent once it has
// played, in the request's brackets (McpAudioLatentReply). A compile plays the bank on a probe with the asset's rates
// and writes the asset in its last step only, as generate_dungeon builds what it solved: a render that fails leaves the
// asset as it was, and no step is ever taken back after the handler returned.

#include "Domains/Audio/Modal/McpModalSteps.h"

#if MCP_HAS_MODAL_GRAPH
#include "Core/Compatibility/McpCompiledFeatures.h"
#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Outputs/McpAudioOutputs.h"
#include "Foundation/McpScopedEditorTransaction.h"

// compile_impact_sound and audit_impact_sound write and play the bank with the MetaSound document builder: a build
// without it reads them unavailable (their records' availability.compiled).
MCP_COMPILED_FEATURE(MODAL_GRAPH)

namespace McpModalSteps
{
namespace
{
// The owner a compile writes into its MetaSound (McpAudioOutputs): a recompile rewrites an asset only this compiler
// made, and one made by hand or by another compiler at assetPath is refused (ASSET_EXISTS).
const TCHAR* const ImpactOwner = TEXT("compile_impact_sound");

struct FRun
{
    TWeakObjectPtr<UEngineWireSubsystem> Self;
    FString RequestId, Action;
    TSharedPtr<FMcpBridgeWebSocket> Socket;
    FInputs In;
    FDerived Derived;
    TStrongObjectPtr<UMetaSoundSource> Probe;
    McpMetaSoundRender::FRates Rates; // what the probe plays at (the asset's when the compile began)
    FString Untouched; // what a refusal before the write says of the asset
    double Seconds = 0.0;
    int32 Pass = 0;
    TSharedPtr<McpMetaSoundRender::FOutput, ESPMode::ThreadSafe> Heard; // the judged render and its share of the budget
    McpMetaSoundRender::FCaller Caller; // whose call it is: the later passes start from the ticker, judged against it
};

TSharedRef<FRun> MakeRun(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, const FInputs& In, FDerived&& Derived)
{
    const TSharedRef<FRun> Run = MakeShared<FRun>();
    Run->Self = Self;
    Run->RequestId = RequestId;
    Run->Action = Action;
    Run->Socket = Socket;
    Run->In = In;
    Run->In.Mesh = nullptr; // read by Derive only; nothing after this tick reads it
    Run->Derived = MoveTemp(Derived);
    Run->Seconds = PlayedSeconds(Run->Derived.Bank); // all it rings: the headroom rule hears the whole sound
    Run->Caller = McpMetaSoundRender::CallerNow();
    return Run;
}

// The probe is let go before any reply: Work runs in the request's brackets.
void Answer(const TSharedRef<FRun>& Run, TFunction<void(UEngineWireSubsystem&)> Work)
{
    if (Run->Probe)
    {
        Run->Probe->MarkAsGarbage();
        Run->Probe.Reset();
    }
    McpAudioHandlers::McpAudioLatentReply(Run->Self, Run->RequestId, Run->Action, MoveTemp(Work));
}

// A refusal before the write: RENDER_FAILED (or the render's own code: PATH_NOT_PERMITTED for a pass that waited for its
// turn and then reached what the caller may not), or WRITE_FAILED when the bank could not be written into the probe.
void Refuse(const TSharedRef<FRun>& Run, const FString& Error, const FString& Code = TEXT("RENDER_FAILED"))
{
    Answer(Run, [Run, Error, Code](UEngineWireSubsystem& Self) { Self.SendAutomationError(Run->Socket, Run->RequestId, Error + Run->Untouched, Code); });
}

// The last step, in the request's brackets: the bank that played written into the asset, saved, and judged.
void Write(UEngineWireSubsystem& Self, FRun& Run)
{
    const FString Folder = FPackageName::GetLongPackagePath(Run.In.AssetPath), Name = FPackageName::GetShortName(Run.In.AssetPath);
    FString Error, Code;
    // Checked again: edits made to the asset while the bank played would be saved with the write (or lost if it is put
    // back), and an asset made there meanwhile is not this compile's.
    McpAudioOutputs::FOutputs Outputs(ImpactOwner);
    if (!Outputs.Check(Folder, Name, UMetaSoundSource::StaticClass(), Error, Code))
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
        return;
    }
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Impact Sound")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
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
    // What played describes the asset only at the rates it played at: settings changed while it played refuse the write.
    const McpMetaSoundRender::FRates Now = McpMetaSoundRender::RatesOf(*Sound, RenderRate);
    const bool bSameRates = Now == Run.Rates;
    if (!bSameRates)
    {
        Error = FString::Printf(TEXT("%s now renders at %d Hz in %d-frame blocks, not at the %d Hz in %d-frame blocks the bank was played and judged at: its settings changed while it played. Compile it again."),
                                *Sound->GetPathName(), Now.SampleRate, Now.BlockFrames, Run.Rates.SampleRate, Run.Rates.BlockFrames);
    }
    // A write that stops part way puts the asset back as it was before the call (one it made is deleted), whatever undo holds.
    if (!bSameRates || !McpModalGraph::Write(*Sound, Run.Derived.Bank, Error))
    {
        const FString Undone = McpAcousticPlace::TakeBack(Transaction, Outputs);
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error + Undone, bSameRates ? TEXT("WRITE_FAILED") : TEXT("RENDER_FAILED"));
        return;
    }
    if (!Outputs.Save(Error))
    {
        // An unsaved write is not left behind: put back as a failed write is.
        const FString Undone = McpAcousticPlace::TakeBack(Transaction, Outputs);
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error + Undone, TEXT("SAVE_FAILED"));
        return;
    }
    Outputs.Keep();
    const FJudged Judged = Judge(Run.Derived, Run.Heard->Rendered[0].Left);
    TSharedPtr<FJsonObject> Resp = Report(Run.In, Run.Derived, &Judged);
    Transaction.DescribeInto(Resp);
    TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
    Proof->SetStringField(TEXT("verdict"), Judged.Failed == 0 ? TEXT("pass") : TEXT("fail"));
    Proof->SetArrayField(TEXT("rules"), Judged.Rules);
    Resp->SetObjectField(TEXT("proof"), Proof);
    Resp->SetStringField(TEXT("assetPath"), Sound->GetPathName());
    const FString Message = FString::Printf(TEXT("%s (%s): %d voxels, %d modes solved, %d resonators in %s; proof %s (%d rules missed)."), *Run.In.SourceName, *Run.In.Material.Name,
                                            Run.Derived.Shape.Voxels.Count(), Run.Derived.Fem.Modes.Num(), Run.Derived.Bank.Resonators.Num(), *Sound->GetPathName(),
                                            Judged.Failed == 0 ? TEXT("pass") : TEXT("fail"), Judged.Failed);
    Resp->SetStringField(TEXT("message"), Message);
    Self.SendAutomationResponse(Run.Socket, Run.RequestId, true, Message, Resp);
}

void Play(const TSharedRef<FRun>& Run);

// Each mode's gain corrected by what the engine played (the pulse the envelope node makes is smoothed by its own
// easing), then the whole bank scaled to a -3 dBFS peak, and played again; the third pass is the one judged.
void Played(const TSharedRef<FRun>& Run, const McpMetaSoundRender::FOutputRef& Output)
{
    const TArray<float>& Samples = Output->Rendered[0].Left;
    McpModalSynth::FBank& Bank = Run->Derived.Bank;
    if (Run->Pass == 0)
    {
        const TArray<McpModalMeasure::FHeard> Heard = McpModalMeasure::Measure(MeasuredSpan(Bank, Samples), RenderRate, Bank.Targets).Modes;
        for (int32 I = 0; I < Heard.Num(); ++I)
        {
            if (Heard[I].bFound && Heard[I].Amplitude > 0.0)
            {
                Bank.Resonators[I].Gain *= float(Bank.Targets[I].Amplitude / Heard[I].Amplitude);
            }
        }
    }
    else if (Run->Pass == 1)
    {
        const float Scale = float(FMath::Pow(10.0, (-3.0 - McpModalMeasure::PeakDb(Samples)) / 20.0));
        for (McpModalSynth::FResonator& Resonator : Bank.Resonators)
        {
            Resonator.Gain *= Scale;
        }
    }
    if (++Run->Pass < 3)
    {
        Play(Run); // this pass's output goes once Done returns: the next pass waits for its share of the budget until then
        return;
    }
    Run->Heard = Output;
    Answer(Run, [Run](UEngineWireSubsystem& Self) { Write(Self, *Run); });
}

// One pass: the bank written into the probe and played.
void Play(const TSharedRef<FRun>& Run)
{
    FString Error, Code;
    if (!McpModalGraph::Write(*Run->Probe, Run->Derived.Bank, Error))
    {
        Refuse(Run, Error, TEXT("WRITE_FAILED"));
        return;
    }
    TArray<McpMetaSoundRender::FJob> Jobs;
    Jobs.Add(McpModalGraph::Job(*Run->Probe, RenderRate, Run->Seconds));
    const McpMetaSoundRender::FDone Done = [Run](const McpMetaSoundRender::FOutputRef& Output, const FString& Failed)
    {
        if (Failed.IsEmpty())
        {
            Played(Run, Output);
        }
        else
        {
            Refuse(Run, Failed, Output->Code);
        }
    };
    if (!McpMetaSoundRender::Start(MoveTemp(Jobs), Done, Run->Caller, Error, Code))
    {
        Refuse(Run, Error, Code);
    }
}
} // namespace

void Compile(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, const FInputs& In, FDerived&& Derived)
{
    const FString Name = FPackageName::GetShortName(In.AssetPath);
    FString Error, Code;
    // Refused before anything plays: engine content, the caller's paths, another kind of asset there, a MetaSound this
    // compiler did not make (ASSET_EXISTS), unsaved changes (UNSAVED_CHANGES).
    if (!McpAudioOutputs::FOutputs(ImpactOwner).Check(FPackageName::GetLongPackagePath(In.AssetPath), Name, UMetaSoundSource::StaticClass(), Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
        return;
    }
    const UMetaSoundSource* Existing = LoadObject<UMetaSoundSource>(nullptr, *(In.AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    const TSharedRef<FRun> Run = MakeRun(Self, RequestId, Socket, Action, In, MoveTemp(Derived));
    Run->Untouched = Existing ? FString::Printf(TEXT(" %s was left as it was."), *Existing->GetPathName()) : FString(TEXT(" Nothing was created."));
    Run->Probe.Reset(McpMetaSoundRender::MakeProbe(TEXT("ImpactSoundProbe"), Existing));
    Run->Rates = McpMetaSoundRender::RatesOf(*Run->Probe, RenderRate);
    Play(Run);
}

void Audit(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, UMetaSoundSource& Sound, const FInputs& In, FDerived&& Derived)
{
    const TSharedRef<FRun> Run = MakeRun(Self, RequestId, Socket, Action, In, MoveTemp(Derived));
    const FString Path = Sound.GetPathName(), SoundName = Sound.GetName();
    TArray<McpMetaSoundRender::FJob> Jobs;
    Jobs.Add(McpModalGraph::Job(Sound, RenderRate, Run->Seconds));
    const McpMetaSoundRender::FDone Done = [Run, Path, SoundName](const McpMetaSoundRender::FOutputRef& Output, const FString& Failed)
    {
        Run->Heard = Output;
        Answer(Run, [Run, Path, SoundName, Failed, Code = Output->Code](UEngineWireSubsystem& Self)
        {
            if (!Failed.IsEmpty())
            {
                Self.SendAutomationError(Run->Socket, Run->RequestId, Failed, Code);
                return;
            }
            const FJudged Judged = Judge(Run->Derived, Run->Heard->Rendered[0].Left);
            TSharedPtr<FJsonObject> Resp = Report(Run->In, Run->Derived, &Judged);
            McpHandlerUtils::MarkNoAssetsChanged(Resp);
            TSharedPtr<FJsonObject> Verdict = MakeShared<FJsonObject>();
            Verdict->SetStringField(TEXT("verdict"), Judged.Failed == 0 ? TEXT("pass") : TEXT("fail"));
            Verdict->SetArrayField(TEXT("rules"), Judged.Rules);
            Resp->SetObjectField(TEXT("audit"), Verdict);
            Resp->SetStringField(TEXT("assetPath"), Path);
            const FString Message = FString::Printf(TEXT("%s played against the modes of %s (%s): audit %s, %d rules missed."), *SoundName, *Run->In.SourceName, *Run->In.Material.Name,
                                                    Judged.Failed == 0 ? TEXT("pass") : TEXT("fail"), Judged.Failed);
            Resp->SetStringField(TEXT("message"), Message);
            Self.SendAutomationResponse(Run->Socket, Run->RequestId, true, Message, Resp);
        });
    };
    FString Error, Code;
    if (!McpMetaSoundRender::Start(MoveTemp(Jobs), Done, Run->Caller, Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
    }
}
} // namespace McpModalSteps
#endif
