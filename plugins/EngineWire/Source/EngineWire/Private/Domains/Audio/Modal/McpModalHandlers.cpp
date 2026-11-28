// Copyright (c) 2025 EngineWire Contributors

// compile_impact_sound and audit_impact_sound: what a static mesh made of a material sounds like when struck, from the
// vibration modes of the mesh itself (McpModalFem on McpModalVoxels), written as a MetaSound bank of the engine's own
// band passes (McpModalGraph) and judged from the MetaSound played offline through the engine's generator.

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Modal/McpModalFem.h"
#include "Domains/Audio/Modal/McpModalGraph.h"
#include "Domains/Audio/Modal/McpModalMeasure.h"
#include "Domains/Audio/Modal/McpModalSynth.h"
#include "Domains/Audio/Modal/McpModalVoxels.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpScopedEditorTransaction.h"

namespace McpAudioHandlers
{
namespace
{
constexpr double RenderRate = 48000.0;

struct FInputs
{
    UStaticMesh* Mesh = nullptr;
    FVector Scale = FVector::OneVector;
    FTransform ToWorld = FTransform::Identity; // the actor's component, for a strike point given in the world
    FString SourceName;
    McpModalFem::FMaterial Material;
    McpModalSynth::FStrike Strike;
    int32 Modes = 24;
    int32 Voxels = 3000;
    double MaxSeconds = 4.0;
    FString AssetPath;
};

bool ReadInputs(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FInputs& Out, FString& OutError, FString& OutCode)
{
    OutCode = TEXT("INVALID_ARGUMENT");
    FString ActorName, MeshPath;
    Payload->TryGetStringField(TEXT("actorName"), ActorName);
    Payload->TryGetStringField(TEXT("meshPath"), MeshPath);
    bool bWorldStrike = false;
    if (!ActorName.IsEmpty())
    {
        AActor* Actor = World ? FindActorByNameInWorldForMcp(World, ActorName, false) : nullptr;
        UStaticMeshComponent* Component = Actor ? Actor->FindComponentByClass<UStaticMeshComponent>() : nullptr;
        if (!Component || !Component->GetStaticMesh())
        {
            OutError = FString::Printf(TEXT("No actor '%s' with a static mesh in the level."), *ActorName);
            OutCode = Actor ? TEXT("INVALID_ARGUMENT") : TEXT("ACTOR_NOT_FOUND");
            return false;
        }
        Out.Mesh = Component->GetStaticMesh();
        Out.Scale = Component->GetComponentScale();
        Out.ToWorld = Component->GetComponentTransform();
        Out.ToWorld.SetScale3D(FVector::OneVector); // the voxels carry the scale
        Out.SourceName = Actor->GetActorLabel();
        bWorldStrike = true;
    }
    else if (!MeshPath.IsEmpty())
    {
        Out.Mesh = LoadObject<UStaticMesh>(nullptr, *MeshPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Out.Mesh)
        {
            OutError = FString::Printf(TEXT("No static mesh at %s."), *MeshPath);
            OutCode = TEXT("ASSET_NOT_FOUND");
            return false;
        }
        Out.Scale = ExtractVectorField(Payload, TEXT("scale"), FVector::OneVector);
        Out.SourceName = Out.Mesh->GetName();
    }
    else
    {
        OutError = TEXT("actorName (a level actor with a static mesh) or meshPath (a static mesh asset) is required.");
        return false;
    }
    // The material: a name from the table, or its constants.
    const TSharedPtr<FJsonObject>* Custom = nullptr;
    FString MaterialName = TEXT("steel");
    if (Payload->TryGetObjectField(TEXT("customMaterial"), Custom) && Custom && Custom->IsValid())
    {
        Out.Material.Name = TEXT("custom");
        (*Custom)->TryGetStringField(TEXT("name"), Out.Material.Name);
        (*Custom)->TryGetNumberField(TEXT("youngPa"), Out.Material.YoungPa);
        (*Custom)->TryGetNumberField(TEXT("poisson"), Out.Material.Poisson);
        (*Custom)->TryGetNumberField(TEXT("densityKgM3"), Out.Material.DensityKgM3);
        (*Custom)->TryGetNumberField(TEXT("lossFactor"), Out.Material.LossFactor);
        if (Out.Material.YoungPa <= 0.0 || Out.Material.DensityKgM3 <= 0.0 || Out.Material.Poisson <= -1.0 || Out.Material.Poisson >= 0.5 || Out.Material.LossFactor <= 0.0)
        {
            OutError = TEXT("customMaterial needs youngPa > 0, densityKgM3 > 0, poisson in (-1, 0.5) and lossFactor > 0.");
            return false;
        }
    }
    else
    {
        Payload->TryGetStringField(TEXT("material"), MaterialName);
        const McpModalFem::FMaterial* Found = McpModalFem::FindMaterial(MaterialName);
        if (!Found)
        {
            TArray<FString> Names;
            for (const McpModalFem::FMaterial& Each : McpModalFem::Materials())
            {
                Names.Add(Each.Name);
            }
            OutError = FString::Printf(TEXT("No material '%s': one of %s, or customMaterial {youngPa, poisson, densityKgM3, lossFactor}."), *MaterialName, *FString::Join(Names, TEXT(", ")));
            return false;
        }
        Out.Material = *Found;
    }
    double Number = 0.0;
    if (Payload->TryGetNumberField(TEXT("modes"), Number)) { Out.Modes = FMath::Clamp(int32(Number), 1, 64); }
    if (Payload->TryGetNumberField(TEXT("voxels"), Number)) { Out.Voxels = FMath::Clamp(int32(Number), 200, 20000); }
    if (Payload->TryGetNumberField(TEXT("maxSeconds"), Number)) { Out.MaxSeconds = FMath::Clamp(Number, 0.2, 20.0); }
    if (Payload->TryGetNumberField(TEXT("contactMs"), Number)) { Out.Strike.ContactMs = FMath::Clamp(Number, 0.05, 20.0); }
    // Struck from above at the top of the bounds unless told where.
    const FBox Bounds = Out.Mesh->GetBoundingBox();
    const FVector Top = FVector(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Max.Z) * Out.Scale;
    Out.Strike.PointCm = Top;
    if (Payload->HasField(TEXT("strikeAt")))
    {
        const FVector At = ExtractVectorField(Payload, TEXT("strikeAt"), FVector::ZeroVector);
        Out.Strike.PointCm = bWorldStrike ? Out.ToWorld.InverseTransformPosition(At) : At;
    }
    if (Payload->HasField(TEXT("strikeDirection")))
    {
        const FVector Along = ExtractVectorField(Payload, TEXT("strikeDirection"), FVector(0, 0, -1));
        Out.Strike.Direction = bWorldStrike ? Out.ToWorld.InverseTransformVector(Along) : Along;
    }
    if (Out.Strike.Direction.IsNearlyZero())
    {
        OutError = TEXT("strikeDirection must not be zero.");
        return false;
    }
    Out.AssetPath = FString::Printf(TEXT("/Game/Audio/Impacts/MS_%s_%s"), *FPaths::MakeValidFileName(Out.SourceName, TEXT('_')), *Out.Material.Name);
    Payload->TryGetStringField(TEXT("assetPath"), Out.AssetPath);
    if (Out.AssetPath.Contains(TEXT(".")))
    {
        Out.AssetPath = FPackageName::ObjectPathToPackageName(Out.AssetPath);
    }
    return true;
}

struct FDerived
{
    McpModalVoxels::FShape Shape;
    McpModalFem::FResult Fem;
    McpModalSynth::FBank Bank;
    double FemSeconds = 0.0;
    double CoarseHz = 0.0;         // the first mode at the coarser voxels
    double CoarseEdgeCm = 0.0;
    double DiscretizationError = 1.0; // estimated relative error of the first mode (Richardson, second order); 1 until estimated
};

// The mesh's modes and the bank they make. The first mode is solved again on coarser voxels and the pair's
// Richardson estimate (second order in the voxel edge) gives the solve's error; while it is over 2% the voxel budget
// doubles (to 20000, while a solve takes under 15 s), each finer solve paired with the one before it.
bool Derive(const FInputs& In, FDerived& Out, FString& OutError)
{
    auto Estimate = [&Out](double CoarseEdgeCm, double CoarseHz)
    {
        const double Ratio = CoarseEdgeCm / (Out.Shape.Voxels.SizeM * 100.0);
        Out.CoarseEdgeCm = CoarseEdgeCm;
        Out.CoarseHz = CoarseHz;
        Out.DiscretizationError = Ratio > 1.05 && Out.Fem.Modes.Num() > 0
            ? FMath::Abs(Out.Fem.Modes[0].Hz - CoarseHz) / (Ratio * Ratio - 1.0) / Out.Fem.Modes[0].Hz : 1.0;
    };
    int32 Budget = In.Voxels;
    if (!McpModalVoxels::Voxelize(In.Mesh, In.Scale, Budget, Out.Shape, OutError))
    {
        return false;
    }
    double Start = FPlatformTime::Seconds();
    if (!McpModalFem::Solve(Out.Shape.Voxels, In.Material, In.Modes, Out.Fem, OutError))
    {
        return false;
    }
    Out.FemSeconds = FPlatformTime::Seconds() - Start;
    {
        // The snap may round a small step back to the same edge: step until it moves.
        const double Edge = Out.Shape.Voxels.SizeM * 100.0;
        McpModalVoxels::FShape Coarse;
        McpModalFem::FResult CoarseFem;
        FString Ignored;
        for (const double Step : {1.25, 1.5, 2.0})
        {
            if (!McpModalVoxels::VoxelizeAt(In.Mesh, In.Scale, Edge * Step, Coarse, Ignored) || Coarse.Voxels.SizeM * 100.0 > Edge * 1.1)
            {
                break;
            }
        }
        if (Coarse.Voxels.SizeM * 100.0 > Edge * 1.05 && McpModalFem::Solve(Coarse.Voxels, In.Material, 1, CoarseFem, Ignored) && CoarseFem.Modes.Num() > 0)
        {
            Estimate(Coarse.Voxels.SizeM * 100.0, CoarseFem.Modes[0].Hz);
        }
    }
    while (Out.DiscretizationError > 0.02 && Budget * 2 <= 20000 && Out.FemSeconds < 15.0)
    {
        Budget *= 2;
        McpModalVoxels::FShape Finer;
        McpModalFem::FResult FinerFem;
        FString Ignored;
        Start = FPlatformTime::Seconds();
        if (!McpModalVoxels::Voxelize(In.Mesh, In.Scale, Budget, Finer, Ignored) || Finer.Voxels.SizeM >= Out.Shape.Voxels.SizeM * 0.97 ||
            !McpModalFem::Solve(Finer.Voxels, In.Material, In.Modes, FinerFem, Ignored) || FinerFem.Modes.Num() == 0)
        {
            break;
        }
        const double CoarseEdgeCm = Out.Shape.Voxels.SizeM * 100.0, CoarseHz = Out.Fem.Modes.Num() > 0 ? Out.Fem.Modes[0].Hz : 0.0;
        Out.Shape = MoveTemp(Finer);
        Out.Fem = MoveTemp(FinerFem);
        Out.FemSeconds = FPlatformTime::Seconds() - Start;
        Estimate(CoarseEdgeCm, CoarseHz);
    }
    if (!McpModalSynth::Model(Out.Shape, Out.Fem, In.Material, In.Strike, In.MaxSeconds, RenderRate, Out.Bank, OutError))
    {
        return false;
    }
    McpModalSynth::Calibrate(Out.Bank);
    return true;
}

struct FJudged
{
    TArray<TSharedPtr<FJsonValue>> Rules;
    int32 Failed = 0;
    TArray<McpModalMeasure::FHeard> Heard;
    double PeakDb = 0.0;
};

#if MCP_HAS_MODAL_GRAPH
void AddRule(FJudged& Judged, const TCHAR* Rule, bool bPass, const FString& Detail)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("rule"), Rule);
    Out->SetBoolField(TEXT("pass"), bPass);
    Out->SetStringField(TEXT("detail"), Detail);
    Judged.Rules.Add(MakeShared<FJsonValueObject>(Out));
    Judged.Failed += bPass ? 0 : 1;
}

// The rules: solve (the modes satisfy K phi = lambda M phi to 1e-4), discretization (the first mode's estimated
// error under 2%, Richardson's estimate from two voxel sizes), modes (every resonator within 40 dB of the loudest is
// heard), pitch (each within 0.5% of its mode, about a twelfth of a semitone), decay (T60 within 10%), balance (levels
// re the loudest within 1.5 dB, for the modes within 40 dB of it), fit (the modes explain 99% of the sound's
// energy after the strike: nothing else rings), headroom (peak between -12 and -1 dBFS).
FJudged Judge(const FDerived& Derived, const TArray<float>& Samples)
{
    FJudged Judged;
    const TArray<McpModalSynth::FTarget>& Targets = Derived.Bank.Targets;
    const McpModalMeasure::FReading Reading = McpModalMeasure::Measure(Samples, RenderRate, Targets);
    Judged.Heard = Reading.Modes;
    Judged.PeakDb = McpModalMeasure::PeakDb(Samples);
    AddRule(Judged, TEXT("solve"), Derived.Fem.LargestResidual <= 1e-4, FString::Printf(TEXT("largest relative residual of K phi = lambda M phi over %d modes: %.1e (%d degrees of freedom, %d rigid modes left out)"),
            Derived.Fem.Modes.Num(), Derived.Fem.LargestResidual, Derived.Fem.Dofs, Derived.Fem.RigidModes));
    const double FirstHz = Derived.Fem.Modes.Num() ? Derived.Fem.Modes[0].Hz : 0.0, EdgeCm = Derived.Shape.Voxels.SizeM * 100.0;
    AddRule(Judged, TEXT("discretization"), Derived.CoarseHz > 0.0 && Derived.DiscretizationError <= 0.02, Derived.CoarseHz > 0.0
            ? FString::Printf(TEXT("first mode %.1f Hz at %.2f cm voxels, %.1f Hz at %.2f cm: estimated error %.2f%%"), FirstHz, EdgeCm, Derived.CoarseHz, Derived.CoarseEdgeCm, 100.0 * Derived.DiscretizationError)
            : FString::Printf(TEXT("first mode %.1f Hz at %.2f cm voxels; no second voxel size to estimate its error from (raise voxels)"), FirstHz, EdgeCm));
    int32 Found = 0, Audible = 0, AudibleFound = 0, PitchWorst = INDEX_NONE, DecayWorst = INDEX_NONE, BalanceWorst = INDEX_NONE;
    double Pitch = 0.0, Decay = 0.0, Balance = 0.0;
    for (int32 I = 0; I < Targets.Num(); ++I)
    {
        const McpModalMeasure::FHeard& Heard = Judged.Heard[I];
        Audible += Targets[I].Db >= -40.0 ? 1 : 0;
        if (!Heard.bFound)
        {
            continue;
        }
        ++Found;
        AudibleFound += Targets[I].Db >= -40.0 ? 1 : 0;
        const double P = FMath::Abs(Heard.Hz / Targets[I].Hz - 1.0), D = FMath::Abs(Heard.T60 / Targets[I].T60 - 1.0);
        if (P > Pitch) { Pitch = P; PitchWorst = I; }
        if (D > Decay) { Decay = D; DecayWorst = I; }
        if (Targets[I].Db >= -40.0)
        {
            const double B = FMath::Abs(Heard.Db - Targets[I].Db);
            if (B > Balance) { Balance = B; BalanceWorst = I; }
        }
    }
    AddRule(Judged, TEXT("modes"), AudibleFound == Audible, FString::Printf(TEXT("%d of the %d resonators within 40 dB of the loudest heard in the played sound (%d of all %d)"),
            AudibleFound, Audible, Found, Targets.Num()));
    auto Worst = [&](int32 I, const TCHAR* What, double Heard, double Wanted)
    {
        return I == INDEX_NONE ? FString(TEXT("exact")) : FString::Printf(TEXT("furthest at mode %d (%.1f Hz): %s %.3f, the model's %.3f"), I + 1, Targets[I].Hz, What, Heard, Wanted);
    };
    AddRule(Judged, TEXT("pitch"), Found > 0 && Pitch <= 0.005, FString::Printf(TEXT("every mode within %.3f%% of its frequency; %s"), 100.0 * Pitch,
            *Worst(PitchWorst, TEXT("Hz"), PitchWorst >= 0 ? Judged.Heard[PitchWorst].Hz : 0.0, PitchWorst >= 0 ? Targets[PitchWorst].Hz : 0.0)));
    AddRule(Judged, TEXT("decay"), Found > 0 && Decay <= 0.10, FString::Printf(TEXT("every mode's T60 within %.1f%%; %s"), 100.0 * Decay,
            *Worst(DecayWorst, TEXT("T60 s"), DecayWorst >= 0 ? Judged.Heard[DecayWorst].T60 : 0.0, DecayWorst >= 0 ? Targets[DecayWorst].T60 : 0.0)));
    AddRule(Judged, TEXT("balance"), Found > 0 && Balance <= 1.5, FString::Printf(TEXT("levels re the loudest within %.2f dB; %s"), Balance,
            *Worst(BalanceWorst, TEXT("dB"), BalanceWorst >= 0 ? Judged.Heard[BalanceWorst].Db : 0.0, BalanceWorst >= 0 ? Targets[BalanceWorst].Db : 0.0)));
    AddRule(Judged, TEXT("fit"), Reading.ResidualShare <= 0.01, FString::Printf(TEXT("the fitted modes leave %.3f%% of the sound's energy from %.0f ms over %.0f ms unexplained"),
            100.0 * Reading.ResidualShare, 1000.0 * Reading.FitFromS, 1000.0 * Reading.FitSeconds));
    AddRule(Judged, TEXT("headroom"), Judged.PeakDb <= -1.0 && Judged.PeakDb >= -12.0, FString::Printf(TEXT("peak %.1f dBFS"), Judged.PeakDb));
    return Judged;
}
#endif

TSharedPtr<FJsonObject> Report(const FInputs& In, const FDerived& Derived, const FJudged* Judged)
{
    TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
    TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("source"), In.SourceName);
    Body->SetStringField(TEXT("material"), In.Material.Name);
    Body->SetNumberField(TEXT("voxels"), Derived.Shape.Voxels.Count());
    Body->SetNumberField(TEXT("voxelCm"), McpRoundTo(Derived.Shape.Voxels.SizeM * 100.0, 1000.0));
    Body->SetNumberField(TEXT("droppedVoxels"), Derived.Shape.Dropped);
    Body->SetNumberField(TEXT("degreesOfFreedom"), Derived.Fem.Dofs);
    Body->SetNumberField(TEXT("massKg"), McpRoundTo(Derived.Fem.MassKg, 1000.0));
    Body->SetNumberField(TEXT("solveSeconds"), McpRoundTo(Derived.FemSeconds, 100.0));
    Body->SetObjectField(TEXT("struckAt"), McpHandlerUtils::VectorToJson(In.ToWorld.TransformPosition(Derived.Bank.StrikeAtCm)));
    Body->SetNumberField(TEXT("contactMs"), In.Strike.ContactMs);
    Body->SetNumberField(TEXT("seconds"), McpRoundTo(Derived.Bank.Seconds, 100.0));
    Body->SetBoolField(TEXT("decayCapped"), Derived.Bank.bCapped);
    Body->SetNumberField(TEXT("modesDropped"), Derived.Bank.Dropped);
    Out->SetObjectField(TEXT("body"), Body);
    TArray<TSharedPtr<FJsonValue>> Modes;
    for (int32 I = 0; I < Derived.Bank.Targets.Num(); ++I)
    {
        const McpModalSynth::FTarget& Target = Derived.Bank.Targets[I];
        TSharedPtr<FJsonObject> Mode = MakeShared<FJsonObject>();
        Mode->SetNumberField(TEXT("hz"), McpRoundTo(Target.Hz, 100.0));
        Mode->SetNumberField(TEXT("t60"), McpRoundTo(Target.T60, 1000.0));
        Mode->SetNumberField(TEXT("db"), McpRoundTo(Target.Db, 10.0));
        if (Target.Merged > 1)
        {
            Mode->SetNumberField(TEXT("merged"), Target.Merged);
        }
        if (Judged && Judged->Heard.IsValidIndex(I) && Judged->Heard[I].bFound)
        {
            TSharedPtr<FJsonObject> Heard = MakeShared<FJsonObject>();
            Heard->SetNumberField(TEXT("hz"), McpRoundTo(Judged->Heard[I].Hz, 100.0));
            Heard->SetNumberField(TEXT("t60"), McpRoundTo(Judged->Heard[I].T60, 1000.0));
            Heard->SetNumberField(TEXT("db"), McpRoundTo(Judged->Heard[I].Db, 10.0));
            Mode->SetObjectField(TEXT("heard"), Heard);
        }
        Modes.Add(MakeShared<FJsonValueObject>(Mode));
    }
    Out->SetArrayField(TEXT("modes"), Modes);
    return Out;
}
} // namespace

bool HandleModalActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket)
{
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
                Self->SendAutomationError(Socket, RequestId, Error, TEXT("RENDER_FAILED"));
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
        SaveLoadedAssetThrottled(Sound, true);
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
