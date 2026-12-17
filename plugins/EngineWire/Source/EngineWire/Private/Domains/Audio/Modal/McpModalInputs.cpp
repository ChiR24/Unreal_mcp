// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS

#include "Domains/Audio/Modal/McpModalSteps.h"

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Modal/McpAudioNumbers.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Outputs/McpAudioOutputs.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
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
        const UObject* Level = Actor->GetLevel();
        Out.Owner = McpAudioOutputs::OwnerOf(FString(TEXT("compile_impact_sound:")) + Actor->GetName(), Level ? *Level : *static_cast<const UObject*>(World));
        Out.bInWorld = true;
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
        Out.Owner = McpAudioOutputs::OwnerOf(TEXT("compile_impact_sound"), *Out.Mesh);
    }
    else
    {
        OutError = TEXT("actorName (a level actor with a static mesh) or meshPath (a static mesh asset) is required.");
        return false;
    }
    if (Out.Scale.ContainsNaN() || FMath::Abs(Out.Scale.X * Out.Scale.Y * Out.Scale.Z) <= UE_SMALL_NUMBER)
    {
        OutError = FString::Printf(TEXT("The scale %s has no volume: each axis must be finite and not zero."), *Out.Scale.ToString());
        return false;
    }
    // The actor's level is the caller's; its mesh need not be (nor the mesh a redirector at meshPath leads to), so the
    // refusal names only what the caller gave.
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Out.Mesh))
    {
        OutError = Out.bInWorld ? FString::Printf(TEXT("The static mesh of '%s' is outside this caller's paths. Nothing was read or changed."), *ActorName)
                                : FString::Printf(TEXT("The static mesh at %s leads outside this caller's paths. Nothing was read or changed."), *MeshPath);
        OutCode = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    // The material: a name from the table, or its constants.
    const TSharedPtr<FJsonObject>* Custom = nullptr;
    FString MaterialName = TEXT("steel");
    if (Payload->TryGetObjectField(TEXT("customMaterial"), Custom) && Custom && Custom->IsValid())
    {
        using McpAudioNumbers::FRange;
        Out.Material.Name = TEXT("custom");
        (*Custom)->TryGetStringField(TEXT("name"), Out.Material.Name);
        if (!McpAudioNumbers::ReadReal(*Custom, TEXT("youngPa"), FRange::Above(0.0), Out.Material.YoungPa, OutError, TEXT("customMaterial.youngPa")) ||
            !McpAudioNumbers::ReadReal(*Custom, TEXT("poisson"), FRange::Open(-1.0, 0.5), Out.Material.Poisson, OutError, TEXT("customMaterial.poisson")) ||
            !McpAudioNumbers::ReadReal(*Custom, TEXT("densityKgM3"), FRange::Above(0.0), Out.Material.DensityKgM3, OutError, TEXT("customMaterial.densityKgM3")) ||
            !McpAudioNumbers::ReadReal(*Custom, TEXT("lossFactor"), FRange::Above(0.0), Out.Material.LossFactor, OutError, TEXT("customMaterial.lossFactor")))
        {
            return false;
        }
        if (Out.Material.YoungPa <= 0.0 || Out.Material.DensityKgM3 <= 0.0 || Out.Material.LossFactor <= 0.0)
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
    using McpAudioNumbers::FRange;
    // mcp-cap: input modes (each mode is a resonator in the graph and a Ritz pair in the solve)
    // mcp-cap: input voxels (the solve's size; refinement stops at the same 20000)
    if (!McpAudioNumbers::ReadWhole(Payload, TEXT("modes"), 1, 64, Out.Modes, OutError) ||
        !McpAudioNumbers::ReadWhole(Payload, TEXT("voxels"), 200, 20000, Out.Voxels, OutError) ||
        !McpAudioNumbers::ReadReal(Payload, TEXT("maxSeconds"), FRange::Closed(0.2, 20.0), Out.MaxSeconds, OutError) ||
        !McpAudioNumbers::ReadReal(Payload, TEXT("contactMs"), FRange::Closed(0.05, 20.0), Out.Strike.ContactMs, OutError))
    {
        return false;
    }
    // Struck at the top centre of the bounds as placed (scaled, mirrored and turned), straight down in the world, unless
    // told where; the solver's space is the mesh's own, scaled.
    const FBox Bounds = Out.Mesh->GetBoundingBox();
    FBox Scaled(ForceInit);
    Scaled += Bounds.Min * Out.Scale;
    Scaled += Bounds.Max * Out.Scale;
    const FBox Placed = Scaled.TransformBy(Out.ToWorld);
    Out.Strike.PointCm = Out.ToWorld.InverseTransformPosition(FVector(Placed.GetCenter().X, Placed.GetCenter().Y, Placed.Max.Z));
    Out.Strike.Direction = Out.ToWorld.InverseTransformVector(FVector(0, 0, -1));
    if (Payload->HasField(TEXT("strikeAt")))
    {
        const FVector At = ExtractVectorField(Payload, TEXT("strikeAt"), FVector::ZeroVector);
        Out.Strike.PointCm = Out.bInWorld ? Out.ToWorld.InverseTransformPosition(At) : At * Out.Scale;
        if (Out.Strike.PointCm.ContainsNaN() || Out.Strike.PointCm.GetAbsMax() > UE_LARGE_WORLD_MAX)
        {
            OutError = TEXT("strikeAt must be a point inside the world's bounds.");
            return false;
        }
    }
    if (Payload->HasField(TEXT("strikeDirection")))
    {
        const FVector Along = ExtractVectorField(Payload, TEXT("strikeDirection"), FVector(0, 0, -1));
        Out.Strike.Direction = Out.bInWorld ? Out.ToWorld.InverseTransformVector(Along) : Along * Out.Scale;
    }
    if (Out.Strike.Direction.ContainsNaN() || Out.Strike.Direction.IsNearlyZero())
    {
        OutError = TEXT("strikeDirection must be finite and not zero.");
        return false;
    }
    // An actor's sound is in its map's folder, a mesh asset's in one folder; the owner names the source, so another source
    // whose default lands on the same path (two maps named Cave, two meshes named SM_Plate) is refused, not written over.
    const FString Folder = Out.bInWorld ? FString::Printf(TEXT("/Game/Audio/Impacts/%s"), *FPaths::MakeValidFileName(FPackageName::GetShortName(World->GetOutermost()), TEXT('_')))
                                        : FString(TEXT("/Game/Audio/Impacts"));
    Out.AssetPath = FString::Printf(TEXT("%s/MS_%s_%s"), *Folder, *FPaths::MakeValidFileName(Out.SourceName, TEXT('_')), *FPaths::MakeValidFileName(Out.Material.Name, TEXT('_')));
    Payload->TryGetStringField(TEXT("assetPath"), Out.AssetPath);
    if (Out.AssetPath.Contains(TEXT(".")))
    {
        Out.AssetPath = FPackageName::ObjectPathToPackageName(Out.AssetPath);
    }
    return true;
}

// The mesh's modes and the bank they make. The first mode is solved again on coarser voxels and the pair's
// Richardson estimate (second order in the voxel edge) gives the solve's error; while it is over 2% (or not yet known)
// the voxels get finer, each finer solve paired with the one before it: the budget doubles, or, where the thinnest
// side's whole count of voxels holds the edge where it is (a plate one voxel thick snaps back to it), one more voxel
// goes across that side; never past 20000 voxels, and not once a solve has taken 15 s.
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
    constexpr int32 MostVoxels = 20000; // mcp-cap: bound voxels (refinement stops where the voxels input does)
    while (Out.DiscretizationError > 0.02)
    {
        if (Out.FemSeconds >= 15.0)
        {
            Out.Unrefined = FString::Printf(TEXT("the solve at %.2f cm took %.1f s, so no finer one was tried"), Out.Shape.Voxels.SizeM * 100.0, Out.FemSeconds);
            break;
        }
        const double Edge = Out.Shape.Voxels.SizeM * 100.0;
        McpModalVoxels::FShape Finer;
        FString Ignored;
        const bool bDoubled = Budget * 2 <= MostVoxels && McpModalVoxels::Voxelize(In.Mesh, In.Scale, Budget * 2, Finer, Ignored) && Finer.Voxels.SizeM < Out.Shape.Voxels.SizeM * 0.97;
        if (bDoubled)
        {
            Budget *= 2;
        }
        else
        {
            const FVector Size = Out.Shape.Bounds.GetSize();
            const double Thinnest = FMath::Max(FMath::Min3(Size.X, Size.Y, Size.Z), 1e-3);
            const int32 Layers = FMath::Max(1, FMath::RoundToInt32(Thinnest / Edge));
            const double Next = Thinnest / (Layers + 1);
            const double Expected = (Out.Shape.Voxels.Count() + Out.Shape.Dropped) * FMath::Pow(Edge / Next, 3.0);
            if (Expected > MostVoxels)
            {
                Out.Unrefined = FString::Printf(TEXT("the next voxel size, %.2f cm (%d voxels across the %.2f cm thinnest side), would hold about %.0f voxels, over %d"),
                                                Next, Layers + 1, Thinnest, Expected, MostVoxels);
                break;
            }
            if (!McpModalVoxels::VoxelizeAt(In.Mesh, In.Scale, Next, Finer, Ignored) || Finer.Voxels.SizeM >= Out.Shape.Voxels.SizeM * 0.97 ||
                Finer.Voxels.Count() + Finer.Dropped > MostVoxels)
            {
                Out.Unrefined = FString::Printf(TEXT("no finer voxels within %d were found (%s)"), MostVoxels, Ignored.IsEmpty() ? TEXT("the size did not change") : *Ignored);
                break;
            }
        }
        McpModalFem::FResult FinerFem;
        Start = FPlatformTime::Seconds();
        if (!McpModalFem::Solve(Finer.Voxels, In.Material, In.Modes, FinerFem, Ignored) || FinerFem.Modes.Num() == 0)
        {
            Out.Unrefined = FString::Printf(TEXT("the solve at %.2f cm failed: %s"), Finer.Voxels.SizeM * 100.0, *Ignored);
            break;
        }
        const double CoarseEdgeCm = Out.Shape.Voxels.SizeM * 100.0, CoarseHz = Out.Fem.Modes.Num() > 0 ? Out.Fem.Modes[0].Hz : 0.0;
        Out.Shape = MoveTemp(Finer);
        Out.Fem = MoveTemp(FinerFem);
        Out.FemSeconds = FPlatformTime::Seconds() - Start;
        Estimate(CoarseEdgeCm, CoarseHz);
        Out.Unrefined.Reset();
    }
    if (!McpModalSynth::Model(Out.Shape, Out.Fem, In.Material, In.Strike, In.MaxSeconds, RenderRate, Out.Bank, OutError))
    {
        return false;
    }
    return McpModalSynth::Calibrate(Out.Bank, &OutError);
}
} // namespace McpModalSteps

#endif
