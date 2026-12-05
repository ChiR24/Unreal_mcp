// Copyright (c) 2025 EngineWire Contributors

#include "Biome/McpBiomeWorld.h"

#include "Components/PrimitiveComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "GameFramework/Volume.h"
#include "Landscape.h"
#include "LandscapeProxy.h"
#include MCP_HIT_RESULT_HEADER

namespace McpBiome
{
FGround ReadGround(UWorld* World, const FSpec& Spec, const AActor* Ignore, int32& OutObstacleSamples)
{
    FGround Ground;
    const FVector2D Size = Spec.Bounds.GetSize();
    // At most 250,000 samples (500 x 500): a metre apart over a quarter of a square kilometre, wider past it.
    Ground.Cell = Spec.CellCm > 0.0 ? Spec.CellCm : FMath::Max(100.0, FMath::Sqrt(Size.X * Size.Y / 250000.0));
    Ground.Width = FMath::Max(2, FMath::FloorToInt(Size.X / Ground.Cell) + 1);
    Ground.Height = FMath::Max(2, FMath::FloorToInt(Size.Y / Ground.Cell) + 1);
    Ground.Origin = Spec.Bounds.Min;
    const int32 Count = Ground.Width * Ground.Height;
    Ground.Z.Init(0.0, Count);
    Ground.Normal.Init(FVector::UpVector, Count);
    Ground.Valid.Init(0, Count);
    OutObstacleSamples = 0;

    FCollisionObjectQueryParams Solids;
    Solids.AddObjectTypesToQuery(ECC_WorldStatic);
    Solids.AddObjectTypesToQuery(ECC_WorldDynamic);
    FCollisionQueryParams Params(SCENE_QUERY_STAT(McpBiomeGround), true);
    if (Ignore)
    {
        Params.AddIgnoredActor(Ignore);
    }
    TArray<FHitResult> Hits;
    for (int32 Index = 0; Index < Count; ++Index)
    {
        const FVector2D At = Ground.Origin + FVector2D(Index % Ground.Width, Index / Ground.Width) * Ground.Cell;
        Hits.Reset();
        World->LineTraceMultiByObjectType(Hits, FVector(At, 500000.0), FVector(At, -500000.0), Solids, Params);
        for (const FHitResult& Hit : Hits)
        {
            const AActor* Actor = Hit.GetActor();
            const UPrimitiveComponent* Part = Hit.GetComponent();
            // Solid as placement judges support: volumes and what does not block WorldStatic are passed through.
            if (!Actor || !Part || Actor->IsA<AVolume>() || Part->GetCollisionResponseToChannel(ECC_WorldStatic) != ECR_Block)
            {
                continue;
            }
            const ALandscapeProxy* Proxy = Cast<ALandscapeProxy>(Actor);
            const bool bGround = Spec.GroundActors.Contains(Actor) || (Proxy && (Spec.GroundActors.Num() == 0 || Spec.GroundActors.Contains(Proxy->GetLandscapeActor())));
            if (bGround && Hit.ImpactNormal.Z > 0.0)
            {
                Ground.Z[Index] = Hit.ImpactPoint.Z;
                Ground.Normal[Index] = Hit.ImpactNormal;
                Ground.Valid[Index] = 1;
            }
            else
            {
                ++OutObstacleSamples;
            }
            break;
        }
    }
    return Ground;
}
} // namespace McpBiome
