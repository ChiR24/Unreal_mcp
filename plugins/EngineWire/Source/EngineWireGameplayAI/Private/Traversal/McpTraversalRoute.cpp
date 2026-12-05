// Copyright (c) 2025 EngineWire Contributors
//
// verify_traversal's parts: the points and actors a request names, a route judged hop by hop (no_hop with the attempt
// that came nearest and any detour, skippable when a jump cuts past platforms, off_floor), and a stored course swept
// again (stale).

#include "Traversal/McpTraversal.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "FlowField/McpFlowFieldNav.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Pawn.h"

namespace McpTraversal
{
bool Locate(UWorld* World, const TSharedPtr<FJsonValue>& Value, FMark& Out, FString& Error)
{
	const TArray<TSharedPtr<FJsonValue>>* Xyz = nullptr;
	if (Value.IsValid() && Value->TryGetArray(Xyz) && Xyz->Num() == 3)
	{
		Out.At = FVector((*Xyz)[0]->AsNumber(), (*Xyz)[1]->AsNumber(), (*Xyz)[2]->AsNumber());
		return true;
	}
	const FString Name = Value.IsValid() ? Value->AsString() : FString();
	Out.Actor = Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, Name, false);
	if (!Out.Actor)
	{
		Error = FString::Printf(TEXT("'%s' is no actor in the level, nor an [x, y, z] point."), *Name);
		return false;
	}
	Out.At = Out.Actor->GetActorLocation();
	return true;
}

int32 FloorOf(const FSurvey& S, const FMark& Mark)
{
	return Mark.Actor && !Mark.Actor->IsA<APawn>() && Mark.Actor->GetClass()->GetName() != TEXT("PlayerStart") ? S.FloorOn(Mark.Actor)
		: S.FloorNear(Mark.At + FVector(0.0, 0.0, S.Moves.StepCm), FMath::Max(1.5 * S.CellCm, 2.0 * S.Moves.RadiusCm));
}

void AddProblem(TArray<TSharedPtr<FJsonValue>>& Problems, const TCHAR* Check, const FString& Text, const TArray<TSharedPtr<FJsonValue>>& At)
{
	if (At.IsEmpty())
	{
		return;
	}
	const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("check"), Check);
	Row->SetNumberField(TEXT("count"), At.Num());
	Row->SetStringField(TEXT("text"), Text);
	Row->SetArrayField(TEXT("at"), At);
	Problems.Add(MakeShared<FJsonValueObject>(Row));
}

TSharedPtr<FJsonValue> AsValue(const TSharedPtr<FJsonObject>& Object) { return MakeShared<FJsonValueObject>(Object); }

void JudgeRoute(const FSurvey& S, const FGraph& G, const TArray<FMark>& Route, TArray<FArc>& Arcs, const TSharedPtr<FJsonObject>& Result,
	TArray<TSharedPtr<FJsonValue>>& Problems)
{
	TArray<int32> On;
	TArray<TSharedPtr<FJsonValue>> OffFloor, NoHop, Skippable, Rows;
	for (const FMark& Each : Route)
	{
		const int32 Floor = FloorOf(S, Each);
		On.Add(Floor == INDEX_NONE ? INDEX_NONE : S.Floors[Floor].Platform);
		if (Floor == INDEX_NONE)
		{
			OffFloor.Add(AsValue(McpFlowFieldNav::Spot(Each.At)));
		}
	}
	for (int32 I = 0; I + 1 < Route.Num(); ++I)
	{
		const int32 P = On[I], Q = On[I + 1];
		const FArc* Hop = P != INDEX_NONE && Q != INDEX_NONE && P != Q ? G.Between(P, Q) : nullptr;
		TSharedPtr<FJsonObject> Row;
		if (P != INDEX_NONE && P == Q)
		{
			Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("kind"), TEXT("walk"));
		}
		else if (Hop)
		{
			Row = ArcJson(*Hop);
			Arcs.Add(*Hop);
		}
		else
		{
			TArray<int32> Via;
			const TArray<int32> Hops = Reach(G, S.Platforms.Num(), P, Via);
			Row = P == INDEX_NONE || Q == INDEX_NONE ? MakeShared<FJsonObject>() : Explain(S, G, TArray<int32>{}, Q);
			const FArc* Near = P == INDEX_NONE || Q == INDEX_NONE ? nullptr : G.Nearest.Find(TPair<int32, int32>(P, Q));
			Row = Near ? ArcJson(*Near) : Row;
			Row->SetStringField(TEXT("kind"), TEXT("none"));
			if (P != INDEX_NONE && Q != INDEX_NONE && Hops[Q] > 0)
			{
				Row->SetNumberField(TEXT("detourHops"), Hops[Q]);
			}
			NoHop.Add(AsValue(Row));
		}
		Row->SetNumberField(TEXT("hop"), I);
		Rows.Add(AsValue(Row));
		for (int32 J = I + 2; J < Route.Num() && P != INDEX_NONE; ++J)
		{
			if (On[J] != INDEX_NONE && On[J] != P && G.Between(P, On[J]))
			{
				const TSharedPtr<FJsonObject> Skip = ArcJson(*G.Between(P, On[J]));
				Skip->SetStringField(TEXT("what"), FString::Printf(TEXT("route %d to %d skips %d"), I, J, J - I - 1));
				Skippable.Add(AsValue(Skip));
			}
		}
	}
	Result->SetArrayField(TEXT("route"), Rows);
	AddProblem(Problems, TEXT("off_floor"), TEXT("Route points with no floor the character stands on."), OffFloor);
	AddProblem(Problems, TEXT("no_hop"), TEXT("Route hops no jump or drop makes; each with the attempt that came nearest, and detourHops when the level offers another way."), NoHop);
	AddProblem(Problems, TEXT("skippable"), TEXT("Jumps that cut the route short, past the platforms between."), Skippable);
}

void JudgeCourse(UWorld* World, const FSurvey& S, const AActor* Course, const TArray<FArc>& Stored, const TSharedPtr<FJsonObject>& Result,
	TArray<TSharedPtr<FJsonValue>>& Problems)
{
	const FMoves& M = S.Moves;
	TArray<TSharedPtr<FJsonValue>> Stale;
	const FCollisionQueryParams Params = QueryParams(World);
	for (int32 H = 0; H < Stored.Num(); ++H)
	{
		const FArc Now = Leap(World, M, Stored[H].From, Stored[H].To, Params);
		const int32 Up = S.FloorNear(Stored[H].From + FVector(0.0, 0.0, 5.0), S.CellCm), Down = S.FloorNear(Stored[H].To + FVector(0.0, 0.0, 5.0), S.CellCm);
		const bool bFloors = Up != INDEX_NONE && Down != INDEX_NONE && FMath::Abs(S.Floors[Up].At.Z - Stored[H].From.Z) < 5.0 && FMath::Abs(S.Floors[Down].At.Z - Stored[H].To.Z) < 5.0;
		if (!bFloors || !Now.bOk || !Now.Velocity.Equals(Stored[H].Velocity, 1.0))
		{
			const TSharedPtr<FJsonObject> Row = ArcJson(Now);
			Row->SetNumberField(TEXT("hop"), H);
			Row->SetStringField(TEXT("what"), !bFloors ? TEXT("a floor moved") : !Now.bOk ? TEXT("the jump no longer works") : TEXT("the jump changed"));
			Stale.Add(AsValue(Row));
		}
	}
	Result->SetStringField(TEXT("course"), Course->GetActorLabel());
	Result->SetNumberField(TEXT("courseHops"), Stored.Num());
	AddProblem(Problems, TEXT("stale"), TEXT("Stored course hops the level no longer matches: build the course again."), Stale);
}
} // namespace McpTraversal
