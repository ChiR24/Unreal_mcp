// Copyright (c) 2025 EngineWire Contributors
//
// One road over the level's ground (McpRoadGround.h), for plan_road and plan_road_network. The ground under a grid of
// cells is read by vertical traces (a landscape, or the actors named as ground; anything else solid is an obstacle,
// nothing at all a gap), and the route is found and straightened by McpRoadPlan and lifted to clear its ground.

#include "Domains/Environment/Roads/McpRoadGround.h"

#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "LandscapeProxy.h"

namespace McpRoadPlanning
{
namespace
{
FString RoadWhyBlocked(const TCHAR* Which, McpRoadGround::ERoadGround Kind, const AActor* Hit)
{
    return Kind == McpRoadGround::ERoadGround::Obstacle
               ? FString::Printf(TEXT("%s is on '%s', an obstacle: name it in groundActors if a road may run on it"), Which, *Hit->GetActorLabel())
               : FString::Printf(TEXT("%s has no collision under it (a create_primitive mesh has none until configure_mesh_collision)"), Which);
}
} // namespace

bool PlanRoute(UWorld* World, const FRoadAsk& Ask, double Start, double SearchDeadline, double ExplainDeadline, FRoadRoute& Out, FString& OutError, FString& OutCode)
{
    using McpRoadGround::ERoadGround;
    const FVector2D From = Ask.From, To = Ask.To;
    const double MaxGrade = Ask.MaxGrade, Width = Ask.Width, Radius = Ask.Radius;
    TSet<const AActor*> Ground = Ask.Ground;
    double FromZ = 0.0, ToZ = 0.0;
    AActor* FromHit = nullptr;
    AActor* ToHit = nullptr;
    // With no groundActors, a road from something other than a landscape runs on that something (a floor mesh).
    if (Ground.Num() == 0 && McpRoadGround::Probe(World, From, Ground, FromZ, FromHit) == ERoadGround::Obstacle)
    {
        Ground.Add(FromHit);
    }
    // The ends are judged by their own points, not their cells: a road may end at a door, its cell touching the wall.
    const ERoadGround FromKind = McpRoadGround::Probe(World, From, Ground, FromZ, FromHit);
    const ERoadGround ToKind = McpRoadGround::Probe(World, To, Ground, ToZ, ToHit);
    if (FromKind != ERoadGround::Ground || ToKind != ERoadGround::Ground)
    {
        OutError = FromKind != ERoadGround::Ground ? RoadWhyBlocked(TEXT("from"), FromKind, FromHit) : RoadWhyBlocked(TEXT("to"), ToKind, ToHit);
        OutCode = TEXT("POINT_BLOCKED");
        return false;
    }
    // The grid over both ends and a margin: half their distance, or half the road a climb between them needs (at least
    // climb / grade long), since a steep climb winds and half the distance left a 40 m hill no room to. A cell is at least
    // 0.48 x the turn radius: one heading notch between two one-cell edges turns at 2.12 cells, so finer cells could not
    // take it, and coarser ones lose the tightest turns (a 3% larger cell could no longer climb a hill at the limit).
    const double Distance = FVector2D::Distance(From, To);
    double Margin = FMath::Max3(0.5 * Distance, 5000.0, 0.5 * FMath::Abs(ToZ - FromZ) / MaxGrade);
    const double Wanted = Distance / FMath::Max3(0.48 * Radius, (Distance + 2.0 * Margin) / 400.0, 100.0);
    // Both ends sit on grid points, to i cells along and j across from from (ends snapped to cell centres began and ended
    // the road up to half a cell diagonal off): the grid is turned to fit, the cell the smallest at least the one wanted.
    FIntPoint Reach(1, 0);
    for (int32 I = 1; I <= FMath::FloorToInt(Wanted); ++I)
    {
        const int32 J = FMath::Min(I, FMath::FloorToInt(FMath::Sqrt(FMath::Max(0.0, Wanted * Wanted - I * I))));
        Reach = I * I + J * J >= Reach.X * Reach.X + Reach.Y * Reach.Y ? FIntPoint(I, J) : Reach;  // a tie: straighter
    }
    McpRoadPlan::FRoadField Field;
    Field.Cell = Distance / FMath::Sqrt(static_cast<double>(Reach.X * Reach.X + Reach.Y * Reach.Y));
    // Ends nearer than one cell are one smaller cell apart, the margin cut to keep at most 400 cells a side.
    Margin = FMath::Min(Margin, (400.0 * Field.Cell - Distance) / 2.0);
    const int32 Rim = FMath::CeilToInt(Margin / Field.Cell);
    Field.Width = 2 * Rim + Reach.X + 1;
    Field.Height = 2 * Rim + Reach.Y + 1;
    Field.Heights.Init(0.0, Field.Width * Field.Height);
    Field.Open.Init(0, Field.Width * Field.Height);
    const FIntPoint FromCell(Rim, Rim), ToCell(Rim + Reach.X, Rim + Reach.Y);
    const double Yaw = FMath::Atan2(To.Y - From.Y, To.X - From.X) - FMath::Atan2(static_cast<double>(Reach.Y), static_cast<double>(Reach.X));
    const FVector2D Along(FMath::Cos(Yaw), FMath::Sin(Yaw)), Across(-Along.Y, Along.X);
    const auto WorldAt = [&](const FIntPoint& Cell) { return From + Along * ((Cell.X - Rim) * Field.Cell) + Across * ((Cell.Y - Rim) * Field.Cell); };
    const FQuat Facing(FVector::UpVector, Yaw);
    ALandscapeProxy* Landscape = nullptr;
    for (int32 Y = 0; Y < Field.Height; ++Y)
    {
        for (int32 X = 0; X < Field.Width; ++X)
        {
            AActor* Hit = nullptr;
            const ERoadGround Kind = McpRoadGround::Probe(World, WorldAt(FIntPoint(X, Y)), Ground, Field.Heights[Y * Field.Width + X], Hit, Field.Cell / 2.0, Facing);
            const bool bEnd = FIntPoint(X, Y) == FromCell || FIntPoint(X, Y) == ToCell;
            Field.Open[Y * Field.Width + X] = Kind == ERoadGround::Ground || bEnd ? 1 : 0;
            Landscape = Landscape ? Landscape : Kind == ERoadGround::Ground ? Cast<ALandscapeProxy>(Hit) : nullptr;
        }
    }
    // Obstacles and gaps keep half the width away, except round the two ends, so a road can end at a door.
    McpRoadPlan::Grow(Field, FMath::CeilToInt(Width / 2.0 / Field.Cell), {FromCell, ToCell});
    int32 Searched = 0;
    bool bStopped = false;
    const TArray<FIntPoint> Lattice = McpRoadPlan::Search(Field, FromCell, ToCell, MaxGrade, Radius, SearchDeadline, Searched, bStopped);
    if (Lattice.Num() == 0)
    {
        // Why: the slope (a route steeper than the limit exists) or the ground (none at all).
        int32 Again = 0;
        bool bAgainStopped = false;
        const TArray<FIntPoint> Steep = bStopped ? TArray<FIntPoint>() : McpRoadPlan::Search(Field, FromCell, ToCell, 10.0, Radius, ExplainDeadline, Again, bAgainStopped);
        const FString Why = bStopped ? FString(TEXT("the search stopped at its time or memory limit"))
                          : Steep.Num() > 0 ? FString::Printf(TEXT("only routes steeper than the limit reach it (one climbs %.0f%%): raise maxGradePercent or lower turnRadius"),
                                                              McpRoadPlan::Measure(Field, McpRoadPlan::Smooth(Field, Steep, 10.0, Radius)).Grade * 100.0)
                          : bAgainStopped ? FString(TEXT("none under the grade limit, and whether a steeper one exists was not settled in time"))
                                          : FString::Printf(TEXT("obstacles or gaps in the ground cut the ends apart for a road %.0f cm wide"), Width);
        OutError = FString::Printf(TEXT("No road: %s (%d states searched in %.1f s)."), *Why, Searched + Again, FPlatformTime::Seconds() - Start);
        OutCode = TEXT("NO_ROUTE");
        return false;
    }
    const TArray<FIntPoint> Route = McpRoadPlan::Smooth(Field, Lattice, MaxGrade, Radius);
    const McpRoadPlan::FMeasure Laid = McpRoadPlan::Measure(Field, Route);

    // Each point lifted above its ground so the road laid straight between them clears it (McpRoadGround::Lift), and the
    // grade taken on the lifted points too: the steeper of the ground under the road and the road itself.
    const TArray<double> Lift = McpRoadGround::Lift(World, Field, Route, WorldAt, Ground, MaxGrade);
    Out.Points.Reset();
    Out.MaxLift = 0.0;
    Out.Grade = Laid.Grade;
    for (int32 Index = 0; Index < Route.Num(); ++Index)
    {
        const FVector2D Flat = WorldAt(Route[Index]);
        const FVector Point(Flat, Field.Heights[Route[Index].Y * Field.Width + Route[Index].X] + Lift[Index]);
        Out.Grade = Index > 0 ? FMath::Max(Out.Grade, FMath::Abs(Point.Z - Out.Points.Last().Z) / FVector2D::Distance(Flat, FVector2D(Out.Points.Last()))) : Out.Grade;
        Out.MaxLift = FMath::Max(Out.MaxLift, Lift[Index]);
        Out.Points.Add(Point);
    }
    Out.Laid = Laid;
    Out.Cell = Field.Cell;
    Out.Searched = Searched;
    Out.Landscape = Landscape;
    return true;
}
} // namespace McpRoadPlanning
