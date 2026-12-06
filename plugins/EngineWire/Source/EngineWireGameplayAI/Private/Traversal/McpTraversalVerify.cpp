// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai verify_traversal: what a character can reach by walking, jumping and dropping. From a start it counts the
// platforms reached (and with expectAll judges every one); to a goal it gives the hops there or the closest failed
// attempt; along a route of points or actors it judges each hop (no_hop, with the attempt that came nearest and any
// detour) and finds platforms the route can skip (skippable); a stored parkour course has each hop swept again (stale
// when its floors moved or its jump no longer clears).

#include "Traversal/McpTraversal.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "FlowField/McpFlowFieldNav.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Pawn.h"
#include "HAL/PlatformTime.h"

namespace McpTraversal
{

bool Judge(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FVerdict& Out)
{
	const double Started = FPlatformTime::Seconds();
	FMoves M;
	if (!MovesFrom(World, Payload, M, Out.Code, Out.Message))
	{
		return false;
	}
	const auto Refuse = [&](const TCHAR* Code, const FString& Message) { Out.Code = Code; Out.Message = Message; return false; };
	TArray<FMark> Route;
	FMark From, To;
	const bool bFrom = Payload->HasField(TEXT("from")), bTo = Payload->HasField(TEXT("to"));
	FString Error;
	if ((bFrom && !Locate(World, Payload->TryGetField(TEXT("from")), From, Error)) || (bTo && !Locate(World, Payload->TryGetField(TEXT("to")), To, Error)))
	{
		return Refuse(TEXT("ACTOR_NOT_FOUND"), Error);
	}
	const TArray<TSharedPtr<FJsonValue>>* RouteValues = nullptr;
	if (Payload->TryGetArrayField(TEXT("route"), RouteValues))
	{
		for (const TSharedPtr<FJsonValue>& Each : *RouteValues)
		{
			if (!Locate(World, Each, Route.AddDefaulted_GetRef(), Error))
			{
				return Refuse(TEXT("ACTOR_NOT_FOUND"), FString::Printf(TEXT("route: %s"), *Error));
			}
		}
	}
	TArray<FArc> Stored;
	const FString CourseName = GetJsonStringField(Payload, TEXT("course"));
	AActor* Course = CourseName.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, CourseName, true);
	Course = Course || CourseName.IsEmpty() ? Course : FindActorByNameInWorldForMcp(World, TEXT("ParkourCourse_") + CourseName, true);
	if (!CourseName.IsEmpty() && (!Course || !ReadCourse(Course, Stored)))
	{
		return Refuse(TEXT("NOT_A_PARKOUR_COURSE"), FString::Printf(TEXT("course: %s is no parkour course actor (build_parkour_course makes one)."), *CourseName));
	}
	if (!bFrom && Route.Num() < 2 && !Course)
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), TEXT("Give from (with to for a goal), a route of two or more points or actors, or a course."));
	}
	// The area: given, else round everything named, wide by margin and deep enough to fall into.
	FBox Area(ForceInit);
	const TSharedPtr<FJsonObject>* Given = nullptr;
	if (Payload->TryGetObjectField(TEXT("area"), Given))
	{
		FMark Low, High;
		if (!Locate(World, (*Given)->TryGetField(TEXT("min")), Low, Error) || !Locate(World, (*Given)->TryGetField(TEXT("max")), High, Error))
		{
			return Refuse(TEXT("INVALID_ARGUMENT"), TEXT("area takes min and max, each [x, y, z]."));
		}
		Area = FBox(Low.At.ComponentMin(High.At), Low.At.ComponentMax(High.At));
	}
	else
	{
		TArray<FMark> All = Route;
		All.Append(bFrom ? TArray<FMark>{From} : TArray<FMark>());
		All.Append(bTo ? TArray<FMark>{To} : TArray<FMark>());
		for (const FMark& Each : All)
		{
			Area += Each.Actor ? Each.Actor->GetComponentsBoundingBox(false, true) : FBox(Each.At, Each.At);
		}
		for (const FArc& Hop : Stored)
		{
			Area += Hop.From;
			Area += Hop.To;
		}
		const double Margin = FMath::Clamp(GetJsonNumberField(Payload, TEXT("marginCm"), 1500.0), 0.0, 100000.0);
		Area = FBox(Area.Min - FVector(Margin, Margin, 1000.0), Area.Max + FVector(Margin, Margin, M.Apex() + 2.0 * M.HalfHeightCm + 100.0));
	}
	FSurvey S;
	if (!Survey(World, M, Area, FMath::Clamp(GetJsonNumberField(Payload, TEXT("cellCm"), M.RadiusCm), 5.0, 1000.0), S, Error))
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), Error);
	}
	const FGraph G = Link(World, S);
	if (G.bTimedOut)
	{
		return Refuse(TEXT("TIMEOUT"), FString::Printf(TEXT("Linking %d platforms passed %.0f s: narrow marginCm or raise cellCm."), S.Platforms.Num(), SurveySeconds));
	}
	TArray<TSharedPtr<FJsonValue>> Problems;
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	if (bFrom)
	{
		const int32 Start = FloorOf(S, From);
		if (Start == INDEX_NONE)
		{
			return Refuse(TEXT("NO_FLOOR"), TEXT("from: the character has no floor to stand on there."));
		}
		TArray<int32> Via;
		const TArray<int32> Hops = Reach(G, S.Platforms.Num(), S.Floors[Start].Platform, Via);
		TArray<TSharedPtr<FJsonValue>> Unreached;
		for (int32 P = 0; P < Hops.Num(); ++P)
		{
			if (Hops[P] < 0 && Unreached.Num() < 32)
			{
				Unreached.Add(AsValue(Explain(S, G, Hops, P)));
			}
		}
		const int32 Reached = Hops.Num() - Hops.FilterByPredicate([](int32 H) { return H < 0; }).Num();
		Result->SetNumberField(TEXT("reachable"), Reached);
		Result->SetArrayField(TEXT("unreachedPlatforms"), Unreached);
		if (GetJsonBoolField(Payload, TEXT("expectAll"), false))
		{
			AddProblem(Problems, TEXT("unreachable"), TEXT("Platforms no walk, jump or drop reaches from from; each with the attempt that came nearest."), Unreached);
		}
		if (bTo)
		{
			const int32 Goal = FloorOf(S, To);
			const int32 GoalPlatform = Goal == INDEX_NONE ? INDEX_NONE : S.Floors[Goal].Platform;
			if (GoalPlatform == INDEX_NONE || Hops[GoalPlatform] < 0)
			{
				const TSharedPtr<FJsonObject> Why = GoalPlatform == INDEX_NONE ? McpFlowFieldNav::Spot(To.At) : Explain(S, G, Hops, GoalPlatform);
				Why->SetStringField(TEXT("what"), GoalPlatform == INDEX_NONE ? TEXT("no floor to stand on at to") : TEXT("to"));
				AddProblem(Problems, TEXT("unreachable_goal"), TEXT("No walk, jump or drop reaches to from from."), {AsValue(Why)});
			}
			else
			{
				TArray<TSharedPtr<FJsonValue>> Path;
				for (int32 At = GoalPlatform; Via[At] != INDEX_NONE; At = G.Ends[Via[At]].Key)
				{
					Path.Insert(AsValue(ArcJson(G.Edges[Via[At]])), 0);
				}
				Result->SetArrayField(TEXT("path"), Path);
			}
		}
	}
	if (!Route.IsEmpty())
	{
		JudgeRoute(S, G, Route, Out.Route, Result, Problems);
	}
	if (Course)
	{
		JudgeCourse(World, S, Course, Stored, Result, Problems);
	}
	const TSharedPtr<FJsonObject> Moves = MakeShared<FJsonObject>();
	Moves->SetStringField(TEXT("source"), M.Source);
	Moves->SetNumberField(TEXT("radiusCm"), M.RadiusCm);
	Moves->SetNumberField(TEXT("halfHeightCm"), M.HalfHeightCm);
	Moves->SetNumberField(TEXT("speedCmS"), M.SpeedCmS);
	Moves->SetNumberField(TEXT("jumpCmS"), M.JumpCmS);
	Moves->SetNumberField(TEXT("gravityCmS2"), M.GravityCmS2);
	Moves->SetNumberField(TEXT("stepCm"), M.StepCm);
	Moves->SetNumberField(TEXT("jumpHeightCm"), FMath::RoundToDouble(M.Apex()));
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetObjectField(TEXT("moves"), Moves);
	Result->SetNumberField(TEXT("cellCm"), FMath::RoundToDouble(S.CellCm));
	Result->SetNumberField(TEXT("floors"), S.Floors.Num());
	Result->SetNumberField(TEXT("platforms"), S.Platforms.Num());
	Result->SetNumberField(TEXT("hops"), G.Edges.Num());
	Result->SetNumberField(TEXT("ms"), FMath::RoundToInt((FPlatformTime::Seconds() - Started) * 1000.0));
	Out.Result = Result;
	Out.bOk = Problems.IsEmpty();
	Out.Message = FString::Printf(TEXT("%d platforms, %d hops between them; %s."), S.Platforms.Num(), G.Edges.Num(),
		Out.bOk ? TEXT("no problems") : *FString::Printf(TEXT("%d kinds of problem"), Problems.Num()));
	return true;
}

bool HandleVerifyTraversal(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("No editor level is open."), TEXT("NO_WORLD"));
		return true;
	}
	FVerdict Verdict;
	if (!Judge(World, Payload, Verdict))
	{
		Bridge.SendAutomationError(Socket, RequestId, Verdict.Message, Verdict.Code);
		return true;
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, Verdict.Message, Verdict.Result);
	return true;
}
} // namespace McpTraversal
