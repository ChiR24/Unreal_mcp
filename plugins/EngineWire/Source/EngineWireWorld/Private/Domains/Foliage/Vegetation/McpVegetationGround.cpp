// Copyright (c) 2025 EngineWire Contributors
//
// The ground vegetation grows on (McpVegetation.h): vertical traces over the area, the first solid thing under each cell
// judged ground (a landscape, or what the request names) or an obstacle, and the room each ground cell has.

#include "Domains/Foliage/Vegetation/McpVegetation.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Landscape/Terrain/McpTerrainCompile.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include MCP_HIT_RESULT_HEADER
#include "GameFramework/Volume.h"
#include "HAL/PlatformTime.h"
#include "InstancedFoliageActor.h"
#include "Landscape.h"
#include "LandscapeProxy.h"

namespace McpVegetation
{
namespace
{
bool IsGround(const AActor* Actor, const TSet<const AActor*>& Ground)
{
    // In a World Partition level the hits land on streaming proxies: a named landscape counts through them.
    const ALandscapeProxy* Proxy = Cast<ALandscapeProxy>(Actor);
    return Ground.Contains(Actor) || (Proxy && (Ground.Num() == 0 || Ground.Contains(Proxy->GetLandscapeActor())));
}
} // namespace

bool TraceGround(UWorld* World, const FVector2D& At, const TSet<const AActor*>& Ground, FHitResult& OutHit, bool& bOutGround)
{
    FCollisionObjectQueryParams Solids;
    Solids.AddObjectTypesToQuery(ECC_WorldStatic);
    Solids.AddObjectTypesToQuery(ECC_WorldDynamic);
    Solids.AddObjectTypesToQuery(ECC_PhysicsBody);
    const FCollisionQueryParams Params(SCENE_QUERY_STAT(McpVegetationGround), false);
    TArray<FHitResult> Hits;
    World->LineTraceMultiByObjectType(Hits, FVector(At, 500000.0), FVector(At, -500000.0), Solids, Params);
    for (const FHitResult& Hit : Hits)
    {
        const AActor* Actor = Hit.GetActor();
        const UPrimitiveComponent* Part = Hit.GetComponent();
        // Volumes, what does not block WorldStatic, and other foliage are not what a plant stands on or is kept from.
        if (!Actor || !Part || Actor->IsA<AVolume>() || Actor->IsA<AInstancedFoliageActor>() || Part->GetCollisionResponseToChannel(ECC_WorldStatic) != ECR_Block)
        {
            continue;
        }
        OutHit = Hit;
        bOutGround = IsGround(Actor, Ground);
        return true;
    }
    return false;
}

bool ReadGround(UWorld* World, const FBox2D& Area, double CellCm, const TSet<const AActor*>& Ground, double Deadline, FGround& Out, FString& OutWhy)
{
    const FVector2D Size = Area.GetSize();
    Out.Cell = FMath::Max3(CellCm, FMath::Sqrt(Size.X * Size.Y / (512.0 * 512.0)), 10.0);
    Out.Width = FMath::Max(1, FMath::CeilToInt(Size.X / Out.Cell));
    Out.Height = FMath::Max(1, FMath::CeilToInt(Size.Y / Out.Cell));
    Out.Origin = Area.Min + FVector2D(0.5 * Out.Cell);
    const int32 Cells = Out.Width * Out.Height;
    Out.Z.Init(0.0f, Cells);
    Out.Normal.Init(FVector3f::UpVector, Cells);
    Out.Kind.Init(0, Cells);
    for (int32 Y = 0; Y < Out.Height; ++Y)
    {
        if (FPlatformTime::Seconds() > Deadline)
        {
            OutWhy = FString::Printf(TEXT("the ground was not read in time (%d of %d rows of %.0f cm cells)"), Y, Out.Height, Out.Cell);
            return false;
        }
        for (int32 X = 0; X < Out.Width; ++X)
        {
            FHitResult Hit;
            bool bGround = false;
            // The last column and row may reach past the area: read at the middle of the part inside it.
            const FVector2D Low = Area.Min + FVector2D(X, Y) * Out.Cell;
            if (TraceGround(World, 0.5 * (Low + FVector2D(FMath::Min(Low.X + Out.Cell, Area.Max.X), FMath::Min(Low.Y + Out.Cell, Area.Max.Y))), Ground, Hit, bGround))
            {
                const int32 I = Y * Out.Width + X;
                Out.Z[I] = Hit.ImpactPoint.Z;
                Out.Normal[I] = FVector3f(Hit.ImpactNormal);
                Out.Kind[I] = bGround ? 1 : 2;
            }
        }
    }
    Out.ComputeClearance();
    return true;
}

void FGround::ComputeClearance()
{
    TArray<uint8> Blocked;
    Blocked.Init(0, Kind.Num());
    for (int32 I = 0; I < Kind.Num(); ++I)
    {
        Blocked[I] = Kind[I] != 1 ? 1 : 0;
    }
    // Measured to the blocked cell's near edge, not its centre: what stands there may fill it.
    const TArray<double> Cells = McpTerrainCompile::ChamferDistance(Width, Height, Blocked);
    ClearanceCm.SetNumUninitialized(Cells.Num());
    for (int32 I = 0; I < Cells.Num(); ++I)
    {
        ClearanceCm[I] = Cells[I] >= 1e8 ? 1.0e9f : static_cast<float>(FMath::Max(0.0, Cells[I] - 0.5) * Cell);
    }
}

bool FGround::Sample(const FVector2D& At, double& OutZ, double& OutSlopeDeg, double& OutClearanceCm) const
{
    const FVector2D Local = (At - Origin) / Cell;
    const int32 X = FMath::RoundToInt(Local.X), Y = FMath::RoundToInt(Local.Y);
    if (X < 0 || Y < 0 || X >= Width || Y >= Height || Kind[Y * Width + X] != 1)
    {
        return false;
    }
    const int32 I = Y * Width + X;
    OutSlopeDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<double>(Normal[I].Z), -1.0, 1.0)));
    OutClearanceCm = ClearanceCm.IsValidIndex(I) ? ClearanceCm[I] : 0.0;
    OutZ = Z[I];
    return true;
}
} // namespace McpVegetation
