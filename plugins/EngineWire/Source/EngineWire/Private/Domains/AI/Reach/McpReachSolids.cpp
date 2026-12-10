// What a reach graph's column judges the surfaces it meets by (McpReachGraph.h): whether a surface lies inside a solid
// the column passed on its way down.

#include "Domains/AI/Reach/McpReachGraph.h"

#include "CollisionQueryParams.h"
#include "Components/PrimitiveComponent.h"
#include "PhysicsEngine/BodySetup.h"

namespace McpReachGraphDetail
{
bool OneSided(UPrimitiveComponent& Component)
{
    const UBodySetup* Setup = Component.GetBodySetup();
    return Setup && Setup->GetCollisionTraceFlag() == CTF_UseComplexAsSimple && !Setup->bDoubleSidedGeometry;
}

// How many solids of a one-sided mesh stand round Feet: the faces turned up over it, met coming down from High, less
// those turned down, met going up from it. A line meets no face from behind, so it counts each solid's way in only.
int32 SolidsAround(UPrimitiveComponent& Mesh, const FVector& Feet, double High)
{
    const FCollisionQueryParams Alone(SCENE_QUERY_STAT(McpReachSolids), false);
    int32 Count = 0;
    for (const double Way : {-1.0, 1.0})
    {
        FHitResult Hit;
        double Z = Way < 0.0 ? High : Feet.Z + 2.0;
        const double End = Way < 0.0 ? Feet.Z + 2.0 : High;
        for (int32 Face = 0; Face < 16 && Mesh.LineTraceComponent(Hit, FVector(Feet.X, Feet.Y, Z), FVector(Feet.X, Feet.Y, End), Alone); ++Face)
        {
            Count -= static_cast<int32>(Way);
            Z = Hit.ImpactPoint.Z + Way;
        }
    }
    return Count;
}

bool UnderAll(const TArray<TWeakObjectPtr<UPrimitiveComponent>, TInlineAllocator<4>>& Above, const FVector& Feet, double High)
{
    for (const TWeakObjectPtr<UPrimitiveComponent>& Blocker : Above)
    {
        if (Blocker.IsValid() && Blocker->Bounds.GetBox().Min.Z > Feet.Z)
        {
            continue; // wholly above the point: it can be a ceiling, never a solid the point is in
        }
        if (Blocker.IsValid() && OneSided(*Blocker))
        {
            if (SolidsAround(*Blocker, Feet, High) > 0)
            {
                return false;
            }
            continue;
        }
        FHitResult Up;
        const FCollisionQueryParams Alone(SCENE_QUERY_STAT(McpReachUnder), false);
        if (!Blocker.IsValid() || !Blocker->LineTraceComponent(Up, Feet + FVector(0.0, 0.0, 2.0), FVector(Feet.X, Feet.Y, High + 100.0), Alone) ||
            Up.bStartPenetrating || Up.ImpactNormal.Z >= 0.0)
        {
            return false;
        }
    }
    return true;
}
} // namespace McpReachGraphDetail
