// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Environment/Roads/McpRoadPlan.h"
#include "Templates/Function.h"

class AActor;
class ALandscapeProxy;
class UWorld;

// What plan_road reads from the level (McpRoadGround.cpp): the ground under a column, and how high above it the route's
// points go so that the road laid on them clears it.
namespace McpRoadGround
{
enum class ERoadGround : uint8
{
    Gap,
    Ground,
    Obstacle,
};

/** The first solid thing under a column: ground (a landscape, or one of Ground), an obstacle, or nothing (a gap). With
    HalfCell, a box over the whole cell (turned by Facing) finds anything else standing on the ground there. */
ERoadGround Probe(UWorld* World, const FVector2D& At, const TSet<const AActor*>& Ground, double& OutZ, AActor*& OutHit,
                  double HalfCell = 0.0, const FQuat& Facing = FQuat::Identity);

/** How far above its ground each route point goes: 10 cm, more where the ground between it and a neighbour rises above
    the straight road joining them, then the lower end of any stretch steeper than MaxGrade raised until none is. */
TArray<double> Lift(UWorld* World, const McpRoadPlan::FRoadField& Field, const TArray<FIntPoint>& Route,
                    TFunctionRef<FVector2D(const FIntPoint&)> WorldAt, const TSet<const AActor*>& Ground, double MaxGrade);
} // namespace McpRoadGround

namespace McpRoadPlanning
{
// One road asked of plan_road or plan_road_network: its ends in world cm, its limits, and what it may run on (empty for
// the landscape, or for what the start stands on).
struct FRoadAsk
{
    FVector2D From = FVector2D::ZeroVector;
    FVector2D To = FVector2D::ZeroVector;
    double MaxGrade = 0.1;
    double Width = 600.0;
    double Radius = 1500.0;
    TSet<const AActor*> Ground;
};

struct FRoadRoute
{
    TArray<FVector> Points;              // world cm, each lifted to clear its ground
    McpRoadPlan::FMeasure Laid;
    double Grade = 0.0;                  // the steeper of the ground under it and the lifted road
    double MaxLift = 0.0;
    double Cell = 0.0;
    int32 Searched = 0;
    ALandscapeProxy* Landscape = nullptr;
};

/** The road between Ask's ends over the level's ground (McpRoadRoute.cpp): searched until SearchDeadline, and on no
    route, why, settled until ExplainDeadline. False with an error code: POINT_BLOCKED or NO_ROUTE. */
bool PlanRoute(UWorld* World, const FRoadAsk& Ask, double Start, double SearchDeadline, double ExplainDeadline, FRoadRoute& Out, FString& OutError, FString& OutCode);
} // namespace McpRoadPlanning
