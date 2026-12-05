// Copyright (c) 2025 EngineWire Contributors
//
// build_environment plan_road: a road between two points over the ground, under a grade limit, round obstacles, with no
// turn tighter than a radius. The ground under a grid of cells is read by vertical traces (a landscape, or the actors
// named as ground; anything else solid is an obstacle, nothing at all a gap), the route is found and straightened by
// McpRoadPlan, and the reply hands it to create_road_spline and configure_landscape_splines as ready calls.

#include "Domains/Environment/Roads/McpRoadGround.h"

#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "HAL/PlatformTime.h"
#include "Landscape.h"
#include "LandscapeProxy.h"

namespace McpRoadPlanning
{
namespace
{
bool RoadReadPoint(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, FVector2D& Out)
{
    const TSharedPtr<FJsonObject>* Point = nullptr;
    return Payload->TryGetObjectField(Field, Point) && Point && (*Point)->TryGetNumberField(TEXT("x"), Out.X) && (*Point)->TryGetNumberField(TEXT("y"), Out.Y);
}

TSharedPtr<FJsonObject> RoadCall(const TCHAR* Action, const TSharedPtr<FJsonObject>& Params)
{
    return McpHandlerUtils::MakeExecuteCall(TEXT("build_environment"), Action, Params);
}
} // namespace

bool HandlePlanRoad(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                    TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Start = FPlatformTime::Seconds();
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FVector2D From, To;
    if (!World || !RoadReadPoint(Payload, TEXT("from"), From) || !RoadReadPoint(Payload, TEXT("to"), To) || FVector2D::Distance(From, To) < 100.0)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("from and to are {x, y} in world cm, at least 1 m apart."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const double MaxGrade = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxGradePercent"), 10.0), 1.0, 60.0) / 100.0;
    const double Width = FMath::Clamp(GetJsonNumberField(Payload, TEXT("width"), 600.0), 100.0, 5000.0);
    const double Radius = FMath::Clamp(GetJsonNumberField(Payload, TEXT("turnRadius"), 1500.0), 200.0, 20000.0);
    TSet<const AActor*> Ground;
    for (const FString& Name : McpGetStringListField(Payload, TEXT("groundActors"), TEXT("")))
    {
        AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
        if (!Actor)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor '%s' to drive on."), *Name), TEXT("ACTOR_NOT_FOUND"));
            return true;
        }
        Ground.Add(Actor);
    }

    FRoadAsk Ask;
    Ask.From = From;
    Ask.To = To;
    Ask.MaxGrade = MaxGrade;
    Ask.Width = Width;
    Ask.Radius = Radius;
    Ask.Ground = Ground;
    FRoadRoute Road;
    FString Error, Code;
    // Both searches inside 22 s of the call, well under the client's 30.
    if (!PlanRoute(World, Ask, Start, Start + 16.0, Start + 22.0, Road, Error, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    const McpRoadPlan::FMeasure& Laid = Road.Laid;
    TArray<TSharedPtr<FJsonValue>> Points, SplinePoints;
    const double Grade = Road.Grade;
    for (const FVector& Point : Road.Points)
    {
        const TSharedPtr<FJsonObject> At = McpHandlerUtils::VectorToJson(FVector(McpRoundTo(Point.X, 1.0), McpRoundTo(Point.Y, 1.0), McpRoundTo(Point.Z, 1.0)));
        Points.Add(MakeShared<FJsonValueObject>(At));
        const TSharedPtr<FJsonObject> Spline = MakeShared<FJsonObject>();
        Spline->SetObjectField(TEXT("position"), At);
        SplinePoints.Add(MakeShared<FJsonValueObject>(Spline));
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("points"), Points);
    Result->SetNumberField(TEXT("lengthM"), McpRoundTo(Laid.LengthCm / 100.0, 10.0));
    Result->SetNumberField(TEXT("climbM"), McpRoundTo(Laid.ClimbCm / 100.0, 10.0));
    Result->SetNumberField(TEXT("maxGradePercent"), McpRoundTo(Grade * 100.0, 10.0));
    if (Laid.MinRadiusCm < TNumericLimits<double>::Max())
    {
        Result->SetNumberField(TEXT("minTurnRadiusM"), McpRoundTo(Laid.MinRadiusCm / 100.0, 10.0));
    }
    Result->SetNumberField(TEXT("switchbacks"), Laid.Switchbacks);
    Result->SetNumberField(TEXT("groundGapCm"), McpRoundTo(Laid.GapCm, 1.0));
    Result->SetNumberField(TEXT("maxLiftCm"), McpRoundTo(Road.MaxLift, 1.0));
    Result->SetNumberField(TEXT("cellCm"), McpRoundTo(Road.Cell, 1.0));
    Result->SetNumberField(TEXT("statesSearched"), Road.Searched);
    Result->SetNumberField(TEXT("seconds"), McpRoundTo(FPlatformTime::Seconds() - Start, 100.0));
    TSharedPtr<FJsonObject> Slab = MakeShared<FJsonObject>();
    Slab->SetStringField(TEXT("name"), TEXT("Road"));
    Slab->SetArrayField(TEXT("points"), SplinePoints);
    Slab->SetNumberField(TEXT("width"), Width);
    Result->SetObjectField(TEXT("nextCall"), RoadCall(TEXT("create_road_spline"), Slab));
    if (ALandscapeProxy* Landscape = Road.Landscape)
    {
        TSharedPtr<FJsonObject> Shaped = MakeShared<FJsonObject>();
        // A streaming proxy answers for the landscape it belongs to, the name configure_landscape_splines takes.
        const AActor* Owner = Landscape->GetLandscapeActor() ? static_cast<const AActor*>(Landscape->GetLandscapeActor()) : Landscape;
        Shaped->SetStringField(TEXT("landscapeName"), Owner->GetActorLabel());
        Shaped->SetArrayField(TEXT("points"), SplinePoints);
        // A landscape spline's width is its half-width (ULandscapeSplineControlPoint::Width): the full width made a band twice
        // as wide as the road.
        Shaped->SetNumberField(TEXT("width"), Width / 2.0);
        Result->SetObjectField(TEXT("landscapeSplineCall"), RoadCall(TEXT("configure_landscape_splines"), Shaped));
    }
    Bridge.SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("A road of %.0f m climbing %.1f m, no grade over %.1f%%, %d switchback(s), through %d point(s). nextCall lays it as a road slab%s."),
                        Laid.LengthCm / 100.0, Laid.ClimbCm / 100.0, Grade * 100.0, Laid.Switchbacks, Road.Points.Num(),
                        Road.Landscape ? TEXT("; landscapeSplineCall makes it a landscape spline that shapes the terrain to it") : TEXT("")), Result);
    return true;
}
} // namespace McpRoadPlanning
