// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai verify_crowd_schedule: whether a crowd's day works on the level's smart objects: every period has a usable
// slot for each agent its activities need, every agent can walk to its place, and arrives within arriveWithinPercent of
// the period; a stored plan is also judged against the slots as they are now (moved, removed or retagged slots, two
// agents on one slot), against the best plan for its schedule, and for the agents that follow it.

#include "Crowd/McpCrowdJudge.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "HAL/PlatformTime.h"

namespace McpCrowd
{
namespace
{
// Per period, per activity: usable slots that carry it.
TArray<int32> Usable(const FSite& Site, const FSchedule& Schedule)
{
	TArray<int32> Count;
	Count.Init(0, Schedule.Activities.Num());
	for (int32 S = 0; S < Site.Level.Slots.Num(); ++S)
	{
		for (int32 K = 0; K < Schedule.Activities.Num(); ++K)
		{
			if (Site.Unusable[S].IsEmpty() && Site.Level.Slots[S].Activities.HasTag(Schedule.Activities[K]))
			{
				++Count[K];
			}
		}
	}
	return Count;
}

TArray<FVector> Targets(const FSite& Site, const FDay& Day, int32 Periods)
{
	TArray<FVector> Out;
	const int32 Agents = Day.Homes.Num();
	for (int32 A = 0; A < Agents; ++A)
	{
		for (int32 P = 0; P < Periods; ++P)
		{
			Out.Add(Day.Slot[P][A] == INDEX_NONE ? Day.Homes[A] : Site.Stand[Day.Slot[P][A]]);
		}
	}
	return Out;
}

void OverCapacity(const FSchedule& Schedule, const TArray<TArray<int32>>& Short, const FSite& Site, Judging::FFinding& Out, FString& Text)
{
	const TArray<int32> Have = Usable(Site, Schedule);
	TArray<FString> Parts;
	for (int32 P = 0; P < Schedule.Periods.Num(); ++P)
	{
		for (int32 K = 0; K < Schedule.Activities.Num() && K < Short[P].Num(); ++K)
		{
			if (Short[P][K] > 0)
			{
				Out.Count += Short[P][K];
				if (Parts.Num() < 8)
				{
					Parts.Add(FString::Printf(TEXT("%s from %s needs %d agents and %d can be placed (%d usable slots carry it)"),
						*Schedule.Activities[K].ToString(), *Judging::Hour(Schedule.Periods[P].From), Schedule.Periods[P].Demand[K],
						Schedule.Periods[P].Demand[K] - Short[P][K], Have[K]));
				}
			}
		}
	}
	Text = FString::Join(Parts, TEXT("; ")) + TEXT(".");
}
} // namespace

bool Judge(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FJudged& Out)
{
	using namespace Judging;
	const double Start = FPlatformTime::Seconds();
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	const bool bSchedule = Payload->TryGetArrayField(TEXT("schedule"), Rows);
	AActor* PlanActor = nullptr;
	FStored Stored;
	FSchedule Schedule;
	FString Error;
	if (!bSchedule)
	{
		const FString Name = GetJsonStringField(Payload, TEXT("plan"), TEXT("CrowdSchedule_") + GetJsonStringField(Payload, TEXT("name"), TEXT("Crowd")));
		PlanActor = FindActorByNameInWorldForMcp(World, Name, false);
		if (!PlanActor)
		{
			Out.ErrorCode = TEXT("ACTOR_NOT_FOUND");
			Out.Message = FString::Printf(TEXT("No schedule given and no plan actor '%s' in the level (plan_crowd_schedule places one)."), *Name);
			return false;
		}
		if (!ReadPlan(PlanActor, Stored, Error))
		{
			Out.ErrorCode = TEXT("NOT_A_CROWD_SCHEDULE");
			Out.Message = Error;
			return false;
		}
		Schedule = Stored.Schedule;
	}
	else if (!ParseSchedule(*Rows, Schedule, Error))
	{
		Out.ErrorCode = TEXT("INVALID_ARGUMENT");
		Out.Message = Error;
		return false;
	}
	FSite Site = Survey(World, SiteOptions(Payload, PlanActor ? Stored.WalkCmS : 600.0));
	if (Site.Level.Objects.IsEmpty())
	{
		Out.ErrorCode = TEXT("NO_SMART_OBJECTS");
		Out.Message = TEXT("The level has no Smart Object components (place_smart_objects gives actors slots).");
		return false;
	}
	const double SecondsPerHour = FMath::Clamp(GetJsonNumberField(Payload, TEXT("secondsPerHour"), PlanActor ? Stored.SecondsPerHour : 60.0), 1.0, 86400.0);
	const double ArrivePercent = FMath::Clamp(GetJsonNumberField(Payload, TEXT("arriveWithinPercent"), PlanActor ? Stored.ArrivePercent : 25.0), 1.0, 100.0);
	const double StartHour = FMath::Clamp(GetJsonNumberField(Payload, TEXT("startHour"), PlanActor ? Stored.StartHour : Schedule.Rows[0].From / 60.0), 0.0, 24.0);
	const int32 StartPeriod = PeriodAt(Schedule, FMath::RoundToInt(StartHour * 60.0));
	const int32 Periods = Schedule.Periods.Num();

	// The homes: the stored plan's, else agents spread round home.
	TArray<FVector> Homes = Stored.Homes;
	if (!PlanActor)
	{
		const int32 Agents = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("agents"), Schedule.MostAgents)), 0, 2000);
		if (Agents < Schedule.MostAgents)
		{
			Out.ErrorCode = TEXT("INVALID_ARGUMENT");
			Out.Message = FString::Printf(TEXT("agents is %d, but the schedule needs %d at once."), Agents, Schedule.MostAgents);
			return false;
		}
		FVector Centre;
		const TSharedPtr<FJsonValue> Home = Payload->TryGetField(TEXT("home"));
		if (!Home.IsValid() || !Point(World, Home, Centre, Error))
		{
			Out.ErrorCode = TEXT("ACTOR_NOT_FOUND");
			Out.Message = Home.IsValid() ? FString::Printf(TEXT("home: %s"), *Error) : FString(TEXT("home is required with a schedule: the actor or [x, y, z] the agents live round."));
			return false;
		}
		Homes = HomesAround(World, Centre, Agents, FMath::Max(2.5 * Site.RadiusCm, 80.0));
		if (Homes.Num() < Agents)
		{
			Out.ErrorCode = TEXT("HOME_OFF_NAVMESH");
			Out.Message = FString::Printf(TEXT("Only %d of %d agents find room on the navmesh round home."), Homes.Num(), Agents);
			return false;
		}
	}

	// The best day for this schedule on today's slots.
	const FDay Best = Plan(Site, Schedule, Homes, StartPeriod);
	TArray<TSharedPtr<FJsonValue>> Problems, PeriodRows;
	FFinding Short, Unreachable, Late, Stale, DoubleBooked, Unstaffed, Understaffed;
	FString ShortText;
	OverCapacity(Schedule, Best.Short, Site, Short, ShortText);
	double BestWorst = 0.0, BestTotal = 0.0;
	double Worst = 0.0, Total = 0.0;
	if (!PlanActor)
	{
		JudgeWalks(Schedule, Best.Walk, Best.WrapWalk, Targets(Site, Best, Periods), Periods, SecondsPerHour, ArrivePercent, StartPeriod, Unreachable, Late,
			Worst, Total, PeriodRows, &Best.Short);
		BestWorst = Worst;
		BestTotal = Total;
	}
	else
	{
		{
			FFinding Ignore1, Ignore2;
			TArray<TSharedPtr<FJsonValue>> Ignore3;
			JudgeWalks(Schedule, Best.Walk, Best.WrapWalk, Targets(Site, Best, Periods), Periods, SecondsPerHour, ArrivePercent, StartPeriod, Ignore1,
				Ignore2, BestWorst, BestTotal, Ignore3, nullptr);
		}
		JudgeStored(World, PlanActor, Stored, Site, StartPeriod, SecondsPerHour, ArrivePercent, Unreachable, Late, Stale, DoubleBooked, Unstaffed, Worst, Total,
			PeriodRows, Best.Short, Understaffed);
	}
	Report(Problems, TEXT("over_capacity"), Short, ShortText);
	Report(Problems, TEXT("unreachable"), Unreachable, TEXT("Agents with no navmesh path to their place."));
	Report(Problems, TEXT("late"), Late, FString::Printf(TEXT("Walks longer than %.0f%% of their period at %.0f cm/s (%.0f s to the schedule hour)."), ArrivePercent, Site.WalkCmS, SecondsPerHour));
	Report(Problems, TEXT("stale"), Stale, TEXT("Places of the stored plan that are no longer a usable slot of their activity (moved, removed, retagged or blocked since planning)."));
	Report(Problems, TEXT("double_booked"), DoubleBooked, TEXT("Two agents of the stored plan on one slot at once."));
	Report(Problems, TEXT("unstaffed"), Unstaffed, TEXT("Agent indices of the stored plan that no actor (or more than one) in the level follows."));
	Report(Problems, TEXT("understaffed"), Understaffed, TEXT("Activities the stored plan sends fewer agents to in a period than the schedule asks for, past what today's slots allow."));
	const double Tolerance = FMath::Clamp(GetJsonNumberField(Payload, TEXT("tolerancePercent"), 10.0), 0.0, 1000.0);
	if (PlanActor && Short.Count == 0 && Worst > BestWorst * (1.0 + Tolerance / 100.0) + 1.0)
	{
		FFinding Slow;
		Slow.Count = 1;
		Report(Problems, TEXT("slow"), Slow, FString::Printf(TEXT("The stored plan's slowest walk is %.1f s; a plan on today's slots makes it %.1f s."), Worst, BestWorst));
	}

	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetStringField(TEXT("judged"), PlanActor ? PlanActor->GetActorLabel() : FString(TEXT("best")));
	Result->SetNumberField(TEXT("agents"), Homes.Num());
	Result->SetArrayField(TEXT("periods"), PeriodRows);
	Result->SetNumberField(TEXT("worstWalkSeconds"), Round(Worst));
	Result->SetNumberField(TEXT("totalWalkSeconds"), Round(Total));
	Result->SetNumberField(TEXT("bestWorstWalkSeconds"), Round(BestWorst));
	Result->SetNumberField(TEXT("bestTotalWalkSeconds"), Round(BestTotal));
	Result->SetNumberField(TEXT("usableSlots"), Site.Unusable.FilterByPredicate([](const FString& Why) { return Why.IsEmpty(); }).Num());
	Result->SetNumberField(TEXT("walkSpeedCmS"), Site.WalkCmS);
	Result->SetNumberField(TEXT("secondsPerHour"), SecondsPerHour);
	Result->SetNumberField(TEXT("ms"), FMath::RoundToInt((FPlatformTime::Seconds() - Start) * 1000.0));
	Out.Result = Result;
	Out.bOk = Problems.IsEmpty();
	Out.Message = FString::Printf(TEXT("%s: %d agents over %d periods, the slowest walk %.1f s (best %.1f s); %s."), PlanActor ? *PlanActor->GetActorLabel() : TEXT("The schedule"),
		Homes.Num(), Periods, Worst, BestWorst, Out.bOk ? TEXT("every agent has a place and gets there in time") : *FString::Printf(TEXT("%d kinds of problem"), Problems.Num()));
	return true;
}
} // namespace McpCrowd
