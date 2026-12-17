// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai run_bot_playtest: a Go-Explore bot plays the running Play session (McpPlaytest::Explore) from from (else
// the first Player Start) toward goals. Problems: goal_unreached (with how near it came) and out_of_bounds (where the
// bot left the area or fell below KillZ). With compareTraversal the cells it stood in are set against verify_traversal's
// platforms from the same start: missed (reachable by the analysis, never stood on) and beyond (stood on, though the
// analysis finds no way there: a route the jump model does not know, or a hole in the level).

#include "Playtest/McpPlaytest.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "FlowField/McpFlowFieldNav.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformTime.h"
#include "Traversal/McpTraversal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpPlaytest
{
namespace
{
TSharedPtr<FJsonValue> Item(const TSharedPtr<FJsonObject>& Object) { return MakeShared<FJsonValueObject>(Object); }

// verify_traversal's view of the same start, set against the cells the bot stood in.
TSharedPtr<FJsonObject> Compare(UWorld* World, UClass* BotClass, const FRun& Run)
{
	McpTraversal::FMoves Moves;
	McpTraversal::ReadMoves(World, BotClass, nullptr, Moves);
	FBox Area(ForceInit);
	for (const FCell& Cell : Run.Cells)
	{
		Area += Cell.Feet;
	}
	Area = Area.ExpandBy(FVector(1500.0, 1500.0, 0.0)) + FBox(Area.Min - FVector(0, 0, 1000.0), Area.Max + FVector(0, 0, Moves.Apex() + 2.0 * Moves.HalfHeightCm + 100.0));
	McpTraversal::FSurvey Survey;
	FString Error;
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	if (!McpTraversal::Survey(World, Moves, Area, Moves.RadiusCm, Survey, Error))
	{
		Out->SetStringField(TEXT("error"), Error);
		return Out;
	}
	const McpTraversal::FGraph Graph = McpTraversal::Link(World, Survey);
	const int32 Start = Survey.FloorNear(Run.Cells[0].Feet + FVector(0.0, 0.0, Moves.StepCm), 2.0 * Survey.CellCm);
	TArray<int32> Via;
	const TArray<int32> Hops = McpTraversal::Reach(Graph, Survey.Platforms.Num(), Start == INDEX_NONE ? INDEX_NONE : Survey.Floors[Start].Platform, Via);
	TSet<int32> Stood;
	for (const FCell& Cell : Run.Cells)
	{
		const int32 Floor = Survey.FloorNear(Cell.Feet + FVector(0.0, 0.0, Moves.StepCm), Survey.CellCm);
		if (Floor != INDEX_NONE)
		{
			Stood.Add(Survey.Floors[Floor].Platform);
		}
	}
	TArray<TSharedPtr<FJsonValue>> Missed, Beyond;
	int32 Reachable = 0;
	for (int32 P = 0; P < Hops.Num(); ++P)
	{
		Reachable += Hops[P] >= 0;
		TArray<TSharedPtr<FJsonValue>>& List = Hops[P] >= 0 ? Missed : Beyond;
		if ((Hops[P] >= 0) != Stood.Contains(P) && List.Num() < 16)
		{
			const TSharedPtr<FJsonObject> Row = McpFlowFieldNav::Spot(Survey.Platforms[P].Box.GetCenter());
			Row->SetStringField(TEXT("platform"), Survey.Platforms[P].Name());
			List.Add(Item(Row));
		}
	}
	Out->SetNumberField(TEXT("platforms"), Survey.Platforms.Num());
	Out->SetNumberField(TEXT("reachable"), Reachable);
	Out->SetNumberField(TEXT("stoodOn"), Stood.Num());
	Out->SetArrayField(TEXT("missed"), Missed);
	Out->SetArrayField(TEXT("beyond"), Beyond);
	return Out;
}
} // namespace

double StandHeight(const AActor& Actor)
{
	const FBox Box = Actor.GetComponentsBoundingBox(false, true);
	return Box.IsValid ? Box.Max.Z : Actor.GetActorLocation().Z;
}

bool HandleRunBotPlaytest(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const auto Refuse = [&](const FString& Code, const FString& Message)
	{
		Bridge.SendAutomationError(Socket, RequestId, Message, Code);
		return true;
	};
	UWorld* World = McpHandlerUtils::GetPlayWorld();
	if (!World)
	{
		return Refuse(TEXT("NOT_PLAYING"), TEXT("The bot plays a running Play In Editor session: start one (control_editor play) first."));
	}
	UClass* BotClass = ACharacter::StaticClass();
	const FString BotPath = GetJsonStringField(Payload, TEXT("bot"));
	if (!BotPath.IsEmpty())
	{
		const UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *BotPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		BotClass = Blueprint ? Blueprint->GeneratedClass.Get() : LoadObject<UClass>(nullptr, *BotPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!BotClass || !BotClass->IsChildOf(ACharacter::StaticClass()))
		{
			return Refuse(TEXT("NOT_A_CHARACTER"), FString::Printf(TEXT("bot names %s, which is no Character Blueprint or class."), *BotPath));
		}
	}
	// A World Partition level streams in only the cells near a player, so an actor named may be absent from Play
	// though placed in the level: the editor's level, which Play copies, places it then.
	UWorld* Placed = McpHandlerUtils::GetEditorWorld();
	FString Error;
	const auto Locate = [&](const TSharedPtr<FJsonValue>& Value, McpTraversal::FMark& Out)
	{
		return McpTraversal::Locate(World, Value, Out, Error) || (Placed && McpTraversal::Locate(Placed, Value, Out, Error));
	};
	McpTraversal::FMark From;
	if (Payload->HasField(TEXT("from")))
	{
		if (!Locate(Payload->TryGetField(TEXT("from")), From))
		{
			return Refuse(TEXT("ACTOR_NOT_FOUND"), FString::Printf(TEXT("from: %s"), *Error));
		}
		// An actor is stood on, as a goal is: its top; a Player Start marks a standing capsule's middle, so its feet.
		if (From.Actor)
		{
			From.At.Z = From.Actor->IsA<APlayerStart>() ? From.At.Z - 88.0 : StandHeight(*From.Actor);
		}
	}
	else
	{
		const auto FirstStart = [](UWorld* In) -> APlayerStart*
		{
			if (!In)
			{
				return nullptr;
			}
			TActorIterator<APlayerStart> It(In);
			return It ? *It : nullptr;
		};
		const APlayerStart* Start = FirstStart(World) ? FirstStart(World) : FirstStart(Placed);
		if (!Start)
		{
			return Refuse(TEXT("INVALID_ARGUMENT"), TEXT("from is required: the level has no Player Start."));
		}
		From.At = Start->GetActorLocation() - FVector(0.0, 0.0, 88.0);
	}
	FOptions O;
	const TArray<TSharedPtr<FJsonValue>>* Goals = nullptr;
	if (Payload->TryGetArrayField(TEXT("goals"), Goals))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Goals)
		{
			McpTraversal::FMark Goal;
			if (!Locate(Each, Goal))
			{
				return Refuse(TEXT("ACTOR_NOT_FOUND"), FString::Printf(TEXT("goals: %s"), *Error));
			}
			// An actor is a place to stand on: its top.
			O.Goals.Add(Goal.Actor ? FVector(Goal.At.X, Goal.At.Y, StandHeight(*Goal.Actor)) : Goal.At);
		}
	}
	O.BudgetSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("seconds"), 600.0), 1.0, 36000.0);
	O.WallSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxWallSeconds"), 120.0), 1.0, 600.0);
	O.CellCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("cellCm"), 100.0), 10.0, 5000.0);
	O.ActionsPerRound = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("actionsPerRound"), 10.0)), 1, 200);
	O.Seed = static_cast<int32>(GetJsonNumberField(Payload, TEXT("seed"), 1.0));
	O.GoalRadiusCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("goalRadiusCm"), 100.0), 1.0, 100000.0);
	O.bStopAtGoals = GetJsonBoolField(Payload, TEXT("stopAtGoals"), true);
	O.KillZ = World->GetWorldSettings() ? World->GetWorldSettings()->KillZ : O.KillZ;
	const TSharedPtr<FJsonObject>* Area = nullptr;
	if (Payload->TryGetObjectField(TEXT("area"), Area))
	{
		McpTraversal::FMark Low, High;
		if (!Locate((*Area)->TryGetField(TEXT("min")), Low) || !Locate((*Area)->TryGetField(TEXT("max")), High))
		{
			return Refuse(TEXT("INVALID_ARGUMENT"), TEXT("area takes min and max, each [x, y, z]."));
		}
		O.Area = FBox(Low.At.ComponentMin(High.At), Low.At.ComponentMax(High.At));
	}
	const double Started = FPlatformTime::Seconds();
	const FRun Run = Explore(World, BotClass, From.At, O);
	if (Run.bSpawnFailed)
	{
		return Refuse(TEXT("SPAWN_FAILED"), FString::Printf(TEXT("The bot (%s) could not be spawned in the play world."), *BotClass->GetName()));
	}
	if (Run.Cells.IsEmpty())
	{
		return Refuse(TEXT("NO_FLOOR"), TEXT("The bot found no floor to stand on at from."));
	}
	TArray<TSharedPtr<FJsonValue>> Problems, GoalRows, Unreached, Outside;
	for (const FGoal& Goal : Run.Goals)
	{
		const TSharedPtr<FJsonObject> Row = McpFlowFieldNav::Spot(Goal.At);
		Row->SetBoolField(TEXT("reached"), Goal.Cell != INDEX_NONE);
		if (Goal.Cell != INDEX_NONE)
		{
			TArray<TSharedPtr<FJsonValue>> Steps;
			for (const FAction& Action : PathTo(Run.Cells, Goal.Cell))
			{
				const TSharedPtr<FJsonObject> Step = MakeShared<FJsonObject>();
				Step->SetNumberField(TEXT("yaw"), Action.Way < 8 ? 45.0 * Action.Way : -1.0);
				Step->SetBoolField(TEXT("jump"), Action.bJump);
				Step->SetNumberField(TEXT("seconds"), FMath::RoundToDouble(Action.Seconds * 100.0) / 100.0);
				Steps.Add(Item(Step));
			}
			Row->SetNumberField(TEXT("atSeconds"), FMath::RoundToDouble(Goal.AtSeconds * 10.0) / 10.0);
			Row->SetBoolField(TEXT("replayed"), Goal.bReplayed);
			Row->SetArrayField(TEXT("actions"), Steps);
		}
		else
		{
			Row->SetNumberField(TEXT("nearestCm"), FMath::RoundToDouble(Goal.NearestCm));
			Unreached.Add(Item(Row));
		}
		GoalRows.Add(Item(Row));
	}
	for (const FVector& At : Run.OutOfBounds)
	{
		Outside.Add(Item(McpFlowFieldNav::Spot(At)));
	}
	McpTraversal::AddProblem(Problems, TEXT("goal_unreached"), TEXT("Goals the bot never stood at within goalRadiusCm; nearestCm is how near it came."), Unreached);
	McpTraversal::AddProblem(Problems, TEXT("out_of_bounds"), TEXT("Floors the bot last stood on before it left the area or fell below KillZ."), Outside);
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetArrayField(TEXT("goals"), GoalRows);
	Result->SetNumberField(TEXT("cells"), Run.Cells.Num());
	Result->SetNumberField(TEXT("rounds"), Run.Rounds);
	Result->SetBoolField(TEXT("stoppedByWallTime"), Run.bWallTimeHit);
	Result->SetNumberField(TEXT("simulatedSeconds"), FMath::RoundToDouble(Run.SimSeconds));
	Result->SetBoolField(TEXT("botLost"), Run.bBotLost);
	if (GetJsonBoolField(Payload, TEXT("compareTraversal"), false))
	{
		Result->SetObjectField(TEXT("traversal"), Compare(World, BotClass, Run));
	}
	Result->SetNumberField(TEXT("ms"), FMath::RoundToInt((FPlatformTime::Seconds() - Started) * 1000.0));
	const int32 Reached = Run.Goals.FilterByPredicate([](const FGoal& G) { return G.Cell != INDEX_NONE; }).Num();
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d cells in %.0f simulated seconds (%d rounds); %d of %d goals reached; %d places out of bounds."),
		Run.Cells.Num(), Run.SimSeconds, Run.Rounds, Reached, Run.Goals.Num(), Run.OutOfBounds.Num()), Result);
	return true;
}
} // namespace McpPlaytest
