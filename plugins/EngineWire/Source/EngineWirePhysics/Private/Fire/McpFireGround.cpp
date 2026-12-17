// Copyright (c) 2025 EngineWire Contributors
//
// The fire grid's ground (McpFire.h): each cell's centre traced straight down on the visibility channel through a
// window TraceSpanCm above and below the region's centre height. An actor met that the caller may not see (another
// team's streamed level or Level Instance) is passed through as if it were not there, never named, and counted.

#include "Fire/McpFire.h"

#include "CollisionQueryParams.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_HIT_RESULT_HEADER
#include "Engine/World.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"

namespace McpFire
{
void TraceGround(UWorld& World, const TArray<const AActor*>& Ignore, const TMap<const AActor*, int32>& ByActor, int32 Default, FGrid& G, TArray<int32>& Number,
                 TArray<FString>& Unmapped, int32& Hidden)
{
    FCollisionQueryParams Params(SCENE_QUERY_STAT(McpFireGround), false);
    for (const AActor* Each : Ignore)
    {
        Params.AddIgnoredActor(Each);
    }
    G.Z.Init(NAN, G.Num());
    Number.Init(-1, G.Num());
    TSet<FString> Named;
    TSet<const AActor*> Passed;
    for (int32 C = 0; C < G.Num(); ++C)
    {
        const FVector At(G.Origin.X + (C % G.Nx) * G.CellCm, G.Origin.Y + (C / G.Nx) * G.CellCm, G.Origin.Z);
        FHitResult Hit;
        bool bHit = World.LineTraceSingleByChannel(Hit, At + FVector(0, 0, TraceSpanCm), At - FVector(0, 0, TraceSpanCm), ECC_Visibility, Params);
        // each pass ignores one more actor for every later cell too, so a cell is traced again at most once per actor
        while (bHit && Hit.GetActor() && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Hit.GetActor()) && !Passed.Contains(Hit.GetActor()))
        {
            Passed.Add(Hit.GetActor());
            Params.AddIgnoredActor(Hit.GetActor());
            bHit = World.LineTraceSingleByChannel(Hit, At + FVector(0, 0, TraceSpanCm), At - FVector(0, 0, TraceSpanCm), ECC_Visibility, Params);
        }
        const AActor* On = bHit ? Hit.GetActor() : nullptr;
        if (!bHit || (On && Passed.Contains(On)))
        {
            continue; // nothing met, or only what this caller may not see (an actor the ignore list did not pass)
        }
        G.Z[C] = Hit.ImpactPoint.Z;
        const int32* Given = On ? ByActor.Find(On) : nullptr;
        if (!Given && On)
        {
            Named.Add(On->GetActorLabel());
        }
        Number[C] = Given ? *Given : Default;
    }
    Unmapped = Named.Array();
    Hidden = Passed.Num();
}
} // namespace McpFire
