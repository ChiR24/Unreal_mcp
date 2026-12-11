// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Modal/McpModalSteps.h"

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineDefines.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"

namespace McpModalSteps
{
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
    // The actor's level is the caller's; its mesh need not be (nor the mesh a redirector at meshPath leads to).
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Out.Mesh))
    {
        OutError = FString::Printf(TEXT("%s is outside this caller's paths. Nothing was read or changed."), *Out.Mesh->GetPathName());
        OutCode = TEXT("PATH_NOT_PERMITTED");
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
        if (Out.Strike.PointCm.ContainsNaN() || Out.Strike.PointCm.GetAbsMax() > UE_LARGE_WORLD_MAX)
        {
            OutError = TEXT("strikeAt must be a point inside the world's bounds.");
            return false;
        }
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
} // namespace McpModalSteps
