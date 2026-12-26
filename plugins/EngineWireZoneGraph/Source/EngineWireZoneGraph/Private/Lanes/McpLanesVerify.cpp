// Copyright (c) 2025 EngineWire Contributors
//
// build_environment verify_lane_graph: the level's ZoneGraph lanes judged for an agent (a car, a walker), changing
// nothing. Problems: stale (shapes changed since the lanes were built), dead_end (a lane leads nowhere: traffic stops at
// its end), cut_off (lanes outside the largest strongly connected part: either no way in from it, or no way back), narrow
// (a lane narrower than the agent), sharp_turn (a bend tighter than the agent's turn radius), off_ground (no ground under
// a lane) and blocked (the agent's box, swept along a lane above the ground, meets something). Conflicts (lanes of one
// intersection that cross or merge) are counted for the traffic simulation.

#include "Lanes/McpLanes.h"

#if MCP_HAS_ZONEGRAPH // the engine plugin this file reads is linked (EngineWireZoneGraph.Build.cs)

#include "CollisionQueryParams.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include MCP_HIT_RESULT_HEADER

namespace McpLanes
{
namespace
{
constexpr int32 MaxRows = 50;

// A row for the first MaxRows findings (null past them); Count counts them all.
TSharedPtr<FJsonObject> Add(TArray<TSharedPtr<FJsonValue>>& Rows, int32& Count, const FVector& At, int32 Lane, const TCHAR* Key = nullptr, double Value = 0.0)
{
	++Count;
	// mcp-cap: reported (each problem's count counts every finding, at lists the first 50)
	if (Rows.Num() >= MaxRows)
	{
		return nullptr;
	}
	const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetField(TEXT("at"), Point(At));
	Row->SetNumberField(TEXT("lane"), Lane);
	if (Key)
	{
		Row->SetNumberField(Key, FMath::RoundToDouble(Value));
	}
	Rows.Add(MakeShared<FJsonValueObject>(Row));
	return Row;
}
} // namespace

bool Judge(UWorld* World, const FAgent& Agent, bool bGround, TSharedPtr<FJsonObject>& Result, FString& Error)
{
	FGraph Graph;
	TArray<AActor*> Stale;
	if (!Read(World, Graph, Stale, Error))
	{
		return false;
	}
	Result = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Problems, StaleRows, DeadEnds, CutOff, Narrow, Sharp, OffGround, Blocked;
	int32 NDead = 0, NNarrow = 0, NSharp = 0, NOff = 0, NBlocked = 0, NCut = 0;
	for (AActor* Each : Stale)
	{
		StaleRows.Add(MakeShared<FJsonValueString>(Each->GetActorNameOrLabel()));
	}
	int32 Largest = INDEX_NONE, Count = 0;
	const TArray<int32> Component = Components(Graph, Largest, Count);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(McpLaneGraph), true);
	const FCollisionObjectQueryParams Solid(FCollisionObjectQueryParams::InitType::AllStaticObjects);
	double Total = 0.0;
	for (int32 Index = 0; Index < Graph.Lanes.Num(); ++Index)
	{
		const FLane& Lane = Graph.Lanes[Index];
		Total += Lane.Length;
		if (Lane.Points.Num() < 2)
		{
			continue;
		}
		if (Lane.Next.IsEmpty())
		{
			Add(DeadEnds, NDead, Lane.Points.Last(), Index);
		}
		if (Component[Index] != Largest)
		{
			Add(CutOff, NCut, Lane.Middle(), Index);
		}
		if (Lane.Width + 0.5 < Agent.WidthCm)
		{
			Add(Narrow, NNarrow, Lane.Middle(), Index, TEXT("widthCm"), Lane.Width);
		}
		FVector Bend;
		const double Radius = Agent.TurnRadiusCm > 0.0 ? TightestRadius(Lane.Points, FMath::Max(50.0, Agent.TurnRadiusCm * 0.25), Bend) : TNumericLimits<double>::Max();
		if (Radius < Agent.TurnRadiusCm)
		{
			Add(Sharp, NSharp, Bend, Index, TEXT("radiusCm"), Radius);
		}
		if (!bGround)
		{
			continue;
		}
		// Fresh each lane, so only this lane's data actor is ignored (the clearing call is named differently across engines).
		Params = FCollisionQueryParams(SCENE_QUERY_STAT(McpLaneGraph), true);
		Params.AddIgnoredActor(Lane.Data);
		bool bOff = false, bHit = false;
		for (double Along = 0.0; Along <= Lane.Length && !(bOff && bHit); Along += 100.0)
		{
			FVector Direction;
			const FVector At = Lane.At(Along, &Direction);
			FHitResult Hit;
			if (!bOff && !World->LineTraceSingleByObjectType(Hit, At + FVector(0.0, 0.0, 50.0), At - FVector(0.0, 0.0, 150.0), Solid, Params))
			{
				bOff = true;
				Add(OffGround, NOff, At, Index);
			}
			// The agent's box, its bottom 40 cm over the lane so kerbs and slopes pass, swept 100 cm on.
			const FVector Half(10.0, Agent.WidthCm * 0.45, Agent.HeightCm * 0.5);
			const FVector Lift(0.0, 0.0, 40.0 + Half.Z);
			if (!bHit && Along + 100.0 <= Lane.Length && !Direction.IsNearlyZero()
				&& World->SweepSingleByObjectType(Hit, At + Lift, Lane.At(Along + 100.0) + Lift, Direction.Rotation().Quaternion(), Solid, FCollisionShape::MakeBox(Half), Params)
				&& Hit.ImpactNormal.Z < 0.7)
			{
				bHit = true;
				if (const TSharedPtr<FJsonObject> Row = Add(Blocked, NBlocked, Hit.ImpactPoint, Index))
				{
					Row->SetStringField(TEXT("by"), Hit.GetActor() ? Hit.GetActor()->GetActorNameOrLabel() : FString());
				}
			}
		}
	}
	int32 Pairs = 0;
	for (const TArray<int32>& With : Conflicts(Graph))
	{
		Pairs += With.Num();
	}
	AddProblem(Problems, TEXT("stale"), TEXT("Zone shapes changed since the lanes were built: build ZoneGraph (or build_lane_graph) again."), StaleRows);
	AddProblem(Problems, TEXT("dead_end"), TEXT("Lanes that lead nowhere: traffic stops at their ends."), DeadEnds, NDead);
	AddProblem(Problems, TEXT("cut_off"), FString::Printf(TEXT("Lanes outside the largest connected part (%d parts): an agent on one cannot get back to the rest, or none can reach it."), Count), CutOff, NCut);
	AddProblem(Problems, TEXT("narrow"), FString::Printf(TEXT("Lanes narrower than the agent's %.0f cm."), Agent.WidthCm), Narrow, NNarrow);
	AddProblem(Problems, TEXT("sharp_turn"), FString::Printf(TEXT("Bends tighter than the agent's %.0f cm turn radius."), Agent.TurnRadiusCm), Sharp, NSharp);
	AddProblem(Problems, TEXT("off_ground"), TEXT("Lanes with no ground within 150 cm under them."), OffGround, NOff);
	AddProblem(Problems, TEXT("blocked"), TEXT("Lanes where the agent's box meets something above the road."), Blocked, NBlocked);
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetNumberField(TEXT("lanes"), Graph.Lanes.Num());
	Result->SetNumberField(TEXT("zones"), Graph.Zones.Num());
	Result->SetNumberField(TEXT("lengthM"), FMath::RoundToDouble(Total) / 100.0);
	Result->SetNumberField(TEXT("parts"), Count);
	Result->SetNumberField(TEXT("conflicts"), Pairs / 2);
	Result->SetStringField(TEXT("world"), World->IsGameWorld() ? TEXT("play") : TEXT("editor"));
	return true;
}

bool HandleVerifyLaneGraph(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	// In Play, the lanes the running level carries (what Mass agents will use); else the editor's level.
	UWorld* World = GEditor ? (McpHandlerUtils::IsPlaySessionRunning() ? McpHandlerUtils::GetPlayWorld() : McpHandlerUtils::GetEditorWorld()) : nullptr;
	FAgent Agent;
	Agent.WidthCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("agentWidthCm"), Agent.WidthCm), 1.0, 10000.0);
	Agent.HeightCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("agentHeightCm"), Agent.HeightCm), 1.0, 10000.0);
	Agent.TurnRadiusCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("turnRadiusCm"), 0.0), 0.0, 100000.0);
	TSharedPtr<FJsonObject> Result;
	FString Error;
	if (!Judge(World, Agent, GetJsonBoolField(Payload, TEXT("checkGround"), true), Result, Error))
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("NO_LANE_GRAPH"));
		return true;
	}
	const TArray<TSharedPtr<FJsonValue>>& Problems = Result->GetArrayField(TEXT("problems"));
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d lanes (%.0f m) in %d parts; %s."), static_cast<int32>(Result->GetNumberField(TEXT("lanes"))),
		Result->GetNumberField(TEXT("lengthM")), static_cast<int32>(Result->GetNumberField(TEXT("parts"))),
		Problems.IsEmpty() ? TEXT("no problems") : *FString::Printf(TEXT("%d kinds of problem"), Problems.Num())), Result);
	return true;
}
} // namespace McpLanes

#endif // MCP_HAS_ZONEGRAPH
