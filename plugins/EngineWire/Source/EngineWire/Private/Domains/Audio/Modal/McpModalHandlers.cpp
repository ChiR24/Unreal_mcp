// Copyright (c) 2025 EngineWire Contributors

// compile_impact_sound and audit_impact_sound: what a static mesh made of a material sounds like when struck, from the
// vibration modes of the mesh itself (McpModalFem on McpModalVoxels), written as a MetaSound bank of the engine's own
// band passes (McpModalGraph) and judged from the MetaSound played offline through the engine's generator.

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Modal/McpModalSteps.h"
#include "Domains/Audio/Modal/McpModalFem.h"
#include "Domains/Audio/Modal/McpModalGraph.h"
#include "Domains/Audio/Modal/McpModalMeasure.h"
#include "Domains/Audio/Modal/McpModalSynth.h"
#include "Domains/Audio/Modal/McpModalVoxels.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpScopedEditorTransaction.h"

namespace McpAudioHandlers
{
bool HandleModalActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    using namespace McpModalSteps;
    const bool bCompile = Lower == TEXT("compile_impact_sound");
    if (!bCompile && Lower != TEXT("audit_impact_sound"))
    {
        return false;
    }
    UWorld* World = McpAudioEditorWorldOrReply(Self, Socket, RequestId);
    if (!World)
    {
        return true;
    }
    FInputs In;
    FString Error, Code;
    if (!ReadInputs(World, Payload, In, Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    FDerived Derived;
    if (!Derive(In, Derived, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("SOLVE_FAILED"));
        return true;
    }
#if MCP_HAS_MODAL_GRAPH
    const FString Name = FPackageName::GetShortName(In.AssetPath);
    UMetaSoundSource* Sound = nullptr;
    TSharedPtr<FJsonObject> Resp;
    TArray<float> Samples;
    const double Seconds = FMath::Min(Derived.Bank.Seconds, 4.0) + 0.05;
    if (bCompile)
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Impact Sound")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        const bool bExisted = LoadObject<UMetaSoundSource>(nullptr, *(In.AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
        Sound = McpAcousticPlace::FindOrCreate<UMetaSoundSource>(FPackageName::GetLongPackagePath(In.AssetPath), Name, Error, Code);
        if (!Sound)
        {
            Self->SendAutomationError(Socket, RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
            return true;
        }
        if (!bExisted)
        {
            TScriptInterface<IMetaSoundDocumentInterface> Document(Sound);
            FMetaSoundFrontendDocumentBuilder Builder(Document);
            Builder.InitDocument();
            FAssetRegistryModule::AssetCreated(Sound);
        }
        // Written, played and measured; each mode's gain corrected by what the engine played (the pulse the envelope
        // node makes is smoothed by its own easing), then the whole bank scaled to a -3 dBFS peak, and played again.
        for (int32 Pass = 0; Pass < 3; ++Pass)
        {
            if (!McpModalGraph::Write(*Sound, Derived.Bank, Error) || !McpModalGraph::Render(*Sound, RenderRate, Seconds, Samples, Error))
            {
                const FString Undone = McpAcousticPlace::TakeBack(Transaction, *Sound, !bExisted);
                Self->SendAutomationError(Socket, RequestId, Error + Undone, TEXT("RENDER_FAILED"));
                return true;
            }
            if (Pass == 0)
            {
                const TArray<McpModalMeasure::FHeard> Heard = McpModalMeasure::Measure(Samples, RenderRate, Derived.Bank.Targets).Modes;
                for (int32 I = 0; I < Heard.Num(); ++I)
                {
                    if (Heard[I].bFound && Heard[I].Amplitude > 0.0)
                    {
                        Derived.Bank.Resonators[I].Gain *= float(Derived.Bank.Targets[I].Amplitude / Heard[I].Amplitude);
                    }
                }
            }
            else if (Pass == 1)
            {
                const float Scale = float(FMath::Pow(10.0, (-3.0 - McpModalMeasure::PeakDb(Samples)) / 20.0));
                for (McpModalSynth::FResonator& Resonator : Derived.Bank.Resonators)
                {
                    Resonator.Gain *= Scale;
                }
            }
        }
        if (!McpAcousticPlace::SaveAll({Sound}, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("SAVE_FAILED"));
            return true;
        }
        const FJudged Judged = Judge(Derived, Samples);
        Resp = Report(In, Derived, &Judged);
        Transaction.DescribeInto(Resp);
        TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
        Proof->SetStringField(TEXT("verdict"), Judged.Failed == 0 ? TEXT("pass") : TEXT("fail"));
        Proof->SetArrayField(TEXT("rules"), Judged.Rules);
        Resp->SetObjectField(TEXT("proof"), Proof);
        Resp->SetStringField(TEXT("assetPath"), Sound->GetPathName());
        const FString Message = FString::Printf(TEXT("%s (%s): %d voxels, %d modes solved, %d resonators in %s; proof %s (%d rules missed)."), *In.SourceName, *In.Material.Name,
                                                Derived.Shape.Voxels.Count(), Derived.Fem.Modes.Num(), Derived.Bank.Resonators.Num(), *Sound->GetPathName(),
                                                Judged.Failed == 0 ? TEXT("pass") : TEXT("fail"), Judged.Failed);
        Resp->SetStringField(TEXT("message"), Message);
        Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
        return true;
    }
    Sound = LoadObject<UMetaSoundSource>(nullptr, *(In.AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Sound)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No MetaSound source at %s."), *In.AssetPath), TEXT("ASSET_NOT_FOUND"));
        return true;
    }
    if (!McpModalGraph::Render(*Sound, RenderRate, Seconds, Samples, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("RENDER_FAILED"));
        return true;
    }
    const FJudged Judged = Judge(Derived, Samples);
    Resp = Report(In, Derived, &Judged);
    McpHandlerUtils::MarkNoAssetsChanged(Resp);
    TSharedPtr<FJsonObject> Audit = MakeShared<FJsonObject>();
    Audit->SetStringField(TEXT("verdict"), Judged.Failed == 0 ? TEXT("pass") : TEXT("fail"));
    Audit->SetArrayField(TEXT("rules"), Judged.Rules);
    Resp->SetObjectField(TEXT("audit"), Audit);
    Resp->SetStringField(TEXT("assetPath"), Sound->GetPathName());
    const FString Message = FString::Printf(TEXT("%s played against the modes of %s (%s): audit %s, %d rules missed."), *Sound->GetName(), *In.SourceName, *In.Material.Name,
                                            Judged.Failed == 0 ? TEXT("pass") : TEXT("fail"), Judged.Failed);
    Resp->SetStringField(TEXT("message"), Message);
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
    return true;
#else
    // The modes are solved on every version; the bank is written with the document builder of UE 5.5 and later.
    const FString Message = FString::Printf(TEXT("%s (%s): %d modes solved; writing and playing the MetaSound bank needs the MetaSound document builder of UE 5.5 or later."),
                                            *In.SourceName, *In.Material.Name, Derived.Fem.Modes.Num());
    Self->SendAutomationResponse(Socket, RequestId, false, Message, Report(In, Derived, nullptr), TEXT("NOT_SUPPORTED_IN_VERSION"));
    return true;
#endif
}
} // namespace McpAudioHandlers
