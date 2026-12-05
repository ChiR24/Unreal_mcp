// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai verify_flow_field: whether every unit on the navmesh reaches a goal by following a flow field. Given goals,
// the field is solved from the navmesh as it is now and proven; given a field actor, its stored directions are walked on
// today's navmesh: a stored step that enters a blocked cell or crosses where the mesh is not joined strands units, and a
// field that no longer matches a fresh solve (the level changed since it was made) is stale.

#include "FlowField/McpFlowFieldStore.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "HAL/PlatformTime.h"

namespace McpFlowFieldActions
{
namespace
{
constexpr double Far = TNumericLimits<double>::Max();

void Add(TArray<TSharedPtr<FJsonValue>>& Problems, const TCHAR* Check, int32 Count, const FString& Text, const McpFlowFieldNav::FNavGrid& Nav,
	const TArray<int32>& Cells)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("check"), Check);
	Out->SetNumberField(TEXT("cells"), Count);
	Out->SetStringField(TEXT("text"), Text);
	TArray<TSharedPtr<FJsonValue>> At;
	for (int32 Index = 0; Index < Cells.Num() && Index < 64; ++Index)
	{
		At.Add(MakeShared<FJsonValueObject>(McpFlowFieldNav::Spot(Nav.At(Cells[Index]))));
	}
	Out->SetArrayField(TEXT("at"), At);
	Problems.Add(MakeShared<FJsonValueObject>(Out));
}

// Cells where the stored field and a fresh solve disagree: one reaches a goal and the other does not, or the arrival
// differs by more than a cell's crossing.
TArray<int32> Stale(const McpFlowFieldNav::FNavGrid& Nav, const McpFlowField::FFlow& Stored, const McpFlowField::FFlow& Fresh, int32& Count)
{
	TArray<int32> Cells;
	Count = 0;
	for (int32 Cell = 0; Cell < Nav.Grid.Num(); ++Cell)
	{
		if (!Nav.Grid.Open(Cell))
		{
			continue;
		}
		const bool bStored = Stored.Arrival[Cell] < Far, bFresh = Fresh.Arrival[Cell] < Far;
		if (bStored != bFresh || (bFresh && FMath::Abs(Stored.Arrival[Cell] - Fresh.Arrival[Cell]) > Nav.Grid.CellCm * Nav.Grid.Cost[Cell] + 1.0))
		{
			++Count;
			if (Cells.Num() < 64)
			{
				Cells.Add(Cell);
			}
		}
	}
	return Cells;
}
} // namespace

bool Judge(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FJudged& Out)
{
	using namespace McpFlowFieldNav;
	const double Began = FPlatformTime::Seconds();
	FReadError Error;
	const auto Fail = [&Out](const FReadError& Why)
	{
		Out.ErrorCode = Why.Code;
		Out.Message = Why.Message;
		return false;
	};
	const FString FieldName = GetJsonStringField(Payload, TEXT("field"));
	const int32 MaxCells = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxCells"), 250000), 100, 4000000);
	const FString Filter = GetJsonStringField(Payload, TEXT("filterClass"));
	FNavGrid Nav;
	TArray<int32> GoalCells;
	TArray<FString> GoalNames;
	McpFlowFieldStore::FStored Stored;
	const AActor* Field = nullptr;
	if (!FieldName.IsEmpty())
	{
		Field = FindActorByNameInWorldForMcp(World, FieldName, false);
		if (!Field)
		{
			return Fail({TEXT("ACTOR_NOT_FOUND"), FString::Printf(TEXT("field names '%s', which is no actor in the level."), *FieldName)});
		}
		if (!McpFlowFieldStore::Read(Field, Stored, Error.Message))
		{
			return Fail({TEXT("NOT_A_FLOW_FIELD"), Error.Message});
		}
		// The field's own layout, over the height of the navigable area it was laid on.
		FBox Navigable;
		FReadError NoArea;
		const bool bArea = Area(World, FString(), Navigable, NoArea);
		const double Half = bArea ? FMath::Max(Navigable.Max.Z - Stored.Origin.Z, Stored.Origin.Z - Navigable.Min.Z) : 1000.0;
		const FBox Bounds(Stored.Origin - FVector(0, 0, Half), Stored.Origin + FVector((Stored.Size.X - 1) * Stored.CellCm, (Stored.Size.Y - 1) * Stored.CellCm, Half));
		// Judged with the filter it was solved with, unless the call names another.
		const FString Solved = Payload->HasField(TEXT("filterClass")) ? Filter : Stored.Filter;
		if (!Read(World, Bounds, Stored.CellCm, FMath::Max(MaxCells, Stored.Size.X * Stored.Size.Y), Solved, Nav, Error, &Stored.Size, &Stored.Origin))
		{
			return Fail(Error);
		}
		TArray<TSharedPtr<FJsonValue>> Points;
		for (const FVector& Goal : Stored.Goals)
		{
			Points.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(Goal.X), MakeShared<FJsonValueNumber>(Goal.Y), MakeShared<FJsonValueNumber>(Goal.Z)}));
		}
		if (!Goals(World, Nav, Points, GoalCells, GoalNames, Error))
		{
			return Fail({TEXT("GOAL_OFF_NAVMESH"), FString::Printf(TEXT("The field's goal is no longer on the navmesh: %s"), *Error.Message)});
		}
	}
	else
	{
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (!Payload->TryGetArrayField(TEXT("goals"), Entries) || !Entries->Num())
		{
			return Fail({TEXT("INVALID_ARGUMENT"), TEXT("Give goals (actor labels or [x, y, z]) to judge a field solved now, or field: a field actor generate_flow_field placed.")});
		}
		FBox Bounds;
		const double Radius = AgentRadius(World);
		const double CellCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("cellCm"), Radius > 0.0 ? FMath::Clamp(Radius, 25.0, 200.0) : 50.0), 10.0, 1000.0);
		if (!Area(World, GetJsonStringField(Payload, TEXT("area")), Bounds, Error) || !Read(World, Bounds, CellCm, MaxCells, Filter, Nav, Error) ||
			!Goals(World, Nav, *Entries, GoalCells, GoalNames, Error))
		{
			return Fail(Error);
		}
	}

	TArray<int32> Unwalkable;
	int32 Rounds = 0;
	FNavGrid Solved = Nav;
	const McpFlowField::FFlow Fresh = SolveWalkable(Solved, GoalCells, Unwalkable, Rounds);
	const McpFlowField::FFlow Judged = Field ? McpFlowFieldStore::AsField(Stored, Nav.Grid) : Fresh;
	if (Field)
	{
		Walkable(Nav, Judged, Unwalkable);
	}
	const McpFlowField::FProof Proof = McpFlowField::Prove(Solved.Grid, Judged, GoalCells);
	McpFlowField::FProof Reach = McpFlowField::Prove(Solved.Grid, Fresh, GoalCells);

	TArray<TSharedPtr<FJsonValue>> Problems;
	if (Reach.UnreachedCount)
	{
		Add(Problems, TEXT("unreachable"), Reach.UnreachedCount, FString::Printf(TEXT("%d navmesh cell(s) have no way to any goal (walled off, or on a floor the goals' floor does not join): a unit there never arrives."), Reach.UnreachedCount), Nav, Reach.Unreached);
	}
	if (Proof.StuckCount)
	{
		Add(Problems, TEXT("stuck"), Proof.StuckCount, FString::Printf(TEXT("%d cell(s) %s, so a unit following it stops or circles."), Proof.StuckCount,
			Field ? TEXT("follow the stored field into a blocked cell, a loop or a dead stop") : TEXT("lead nowhere in the field")), Nav, Proof.Stuck);
	}
	if (Unwalkable.Num())
	{
		Add(Problems, TEXT("unwalkable"), Unwalkable.Num(), FString::Printf(TEXT("%d step(s) of the field cross where the navmesh is not joined (a gap or a ledge), so a unit walks into a wall or off an edge%s."),
			Unwalkable.Num(), Field ? TEXT(" (generate_flow_field again routes round them)") : TEXT(": the cells are finer than the gap, lower cellCm")), Nav, Unwalkable);
	}
	int32 StaleCount = 0;
	if (Field)
	{
		const TArray<int32> StaleCells = Stale(Nav, Judged, Fresh, StaleCount);
		if (StaleCount)
		{
			Add(Problems, TEXT("stale"), StaleCount, FString::Printf(TEXT("%d cell(s) of the stored field no longer match the navmesh (the level changed since it was made): generate_flow_field again."), StaleCount), Nav, StaleCells);
		}
	}

	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Out.bOk = Problems.Num() == 0;
	Result->SetStringField(TEXT("verdict"), Out.bOk ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("problems"), Problems);
	if (Field)
	{
		Result->SetStringField(TEXT("field"), Field->GetActorLabel());
	}
	TArray<TSharedPtr<FJsonValue>> Names;
	for (const FString& Name : GoalNames)
	{
		Names.Add(MakeShared<FJsonValueString>(Name));
	}
	Result->SetArrayField(TEXT("goals"), Names);
	Result->SetNumberField(TEXT("cells"), Nav.Grid.Num());
	Result->SetNumberField(TEXT("open"), Proof.Open);
	Result->SetNumberField(TEXT("reached"), Proof.Reached);
	Result->SetNumberField(TEXT("unreachableCells"), Reach.UnreachedCount);
	Result->SetNumberField(TEXT("stuckCells"), Proof.StuckCount);
	Result->SetNumberField(TEXT("unwalkableSteps"), Unwalkable.Num());
	Result->SetNumberField(TEXT("staleCells"), StaleCount);
	Result->SetNumberField(TEXT("longestWalk"), Proof.LongestWalk);
	Result->SetNumberField(TEXT("farthestArrival"), FMath::RoundToDouble(Proof.MaxArrival));
	if (Proof.Farthest != INDEX_NONE)
	{
		Result->SetObjectField(TEXT("farthest"), Spot(Nav.At(Proof.Farthest)));
	}
	Result->SetNumberField(TEXT("cellCm"), Nav.Grid.CellCm);
	Result->SetNumberField(TEXT("width"), Nav.Grid.Width);
	Result->SetNumberField(TEXT("height"), Nav.Grid.Height);
	Result->SetNumberField(TEXT("agentRadius"), Nav.RadiusCm);
	Result->SetNumberField(TEXT("ledgeRounds"), Rounds);
	Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
	Out.Result = Result;
	Out.Message = Out.bOk
		? FString::Printf(TEXT("Every one of %d navmesh cell(s) follows the field to a goal; the farthest walks %d step(s)."), Proof.Open, Proof.LongestWalk)
		: FString::Printf(TEXT("%d problem(s): %d unreachable, %d stuck, %d unwalkable step(s), %d stale of %d navmesh cell(s)."),
			Problems.Num(), Reach.UnreachedCount, Proof.StuckCount, Unwalkable.Num(), StaleCount, Proof.Open);
	return true;
}

bool HandleVerifyFlowField(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("No editor level is open."), TEXT("NO_WORLD"));
		return true;
	}
	FJudged Judged;
	if (!Judge(World, Payload, Judged))
	{
		Bridge.SendAutomationError(Socket, RequestId, Judged.Message, Judged.ErrorCode);
		return true;
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, Judged.Message, Judged.Result);
	return true;
}
} // namespace McpFlowFieldActions
