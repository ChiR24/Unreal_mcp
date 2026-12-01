#pragma once

#include "Components/PrimitiveComponent.h"
#include "Debug/DebugDrawComponent.h"
#include "GameFramework/Actor.h"

// The actor's world bounding box as control_actor list and the world graph (inspect query_world) both read it:
// GetActorBounds' without debug-draw components (the gameplay debugger's renderer claims a million-unit box round the
// origin, which put its replicator at distance 0 from every point in PIE) and without editor-only ones (a camera's
// frustum claims a world-sized box). An actor with no bounds left (a camera, a target point) is the point at its
// location, not the world origin.
inline FBox McpListedActorBox(const AActor* Actor)
{
    FBox Box(ForceInit);
    Actor->ForEachComponent<UPrimitiveComponent>(false, [&Box](const UPrimitiveComponent* Primitive)
    {
        if (Primitive->IsRegistered() && !Primitive->IsEditorOnly() && !Primitive->IsA<UDebugDrawComponent>())
        {
            Box += Primitive->Bounds.GetBox();
        }
    });
    return Box.IsValid ? Box : FBox(Actor->GetActorLocation(), Actor->GetActorLocation());
}

// How far Point is from Box: 0 when the box contains it.
inline double McpDistanceToBox(const FBox& Box, const FVector& Point)
{
    FVector Origin, Extent;
    Box.GetCenterAndExtents(Origin, Extent);
    const FVector Outside = (Point - Origin).GetAbs() - Extent;
    return FVector(FMath::Max(Outside.X, 0.0), FMath::Max(Outside.Y, 0.0), FMath::Max(Outside.Z, 0.0)).Size();
}
