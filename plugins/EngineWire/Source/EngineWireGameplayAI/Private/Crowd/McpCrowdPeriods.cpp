// Copyright (c) 2025 EngineWire Contributors

#include "Crowd/McpCrowd.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpCrowd
{
namespace
{
constexpr int32 MinutesPerDay = 24 * 60;

int32 Wrap(int32 Minute)
{
	return ((Minute % MinutesPerDay) + MinutesPerDay) % MinutesPerDay;
}
} // namespace

bool FRow::Covers(int32 Minute) const
{
	const int32 Length = To == From ? MinutesPerDay : Wrap(To - From);
	return Wrap(Minute - From) < Length;
}

void Split(FSchedule& Schedule)
{
	Schedule.Activities.Reset();
	for (const FRow& Row : Schedule.Rows)
	{
		Schedule.Activities.AddUnique(Row.Activity);
	}
	TArray<int32> Breaks;
	for (const FRow& Row : Schedule.Rows)
	{
		Breaks.AddUnique(Wrap(Row.From));
		if (Row.To != Row.From)
		{
			Breaks.AddUnique(Wrap(Row.To));
		}
	}
	Breaks.Sort();
	Schedule.Periods.Reset();
	Schedule.MostAgents = 0;
	if (Breaks.IsEmpty())
	{
		Breaks.Add(0);
	}
	if (Breaks[0] != 0)
	{
		Breaks.Insert(0, 0);  // midnight starts a period, so the periods tile the day from 0
	}
	for (int32 Index = 0; Index < Breaks.Num(); ++Index)
	{
		FPeriod Period;
		Period.From = Breaks[Index];
		Period.Minutes = (Index + 1 < Breaks.Num() ? Breaks[Index + 1] : MinutesPerDay) - Period.From;
		Period.Demand.Init(0, Schedule.Activities.Num());
		int32 Together = 0;
		for (const FRow& Row : Schedule.Rows)
		{
			if (Row.Covers(Period.From))
			{
				Period.Demand[Schedule.Activities.IndexOfByKey(Row.Activity)] += Row.Agents;
				Together += Row.Agents;
			}
		}
		Schedule.MostAgents = FMath::Max(Schedule.MostAgents, Together);
		Schedule.Periods.Add(MoveTemp(Period));
	}
	// Neighbouring periods that ask for the same thing are one period.
	for (int32 Index = Schedule.Periods.Num() - 1; Index > 0; --Index)
	{
		if (Schedule.Periods[Index].Demand == Schedule.Periods[Index - 1].Demand)
		{
			Schedule.Periods[Index - 1].Minutes += Schedule.Periods[Index].Minutes;
			Schedule.Periods.RemoveAt(Index);
		}
	}
}

int32 PeriodAt(const FSchedule& Schedule, int32 Minute)
{
	Minute = Wrap(Minute);
	for (int32 Index = Schedule.Periods.Num() - 1; Index >= 0; --Index)
	{
		if (Schedule.Periods[Index].From <= Minute)
		{
			return Index;
		}
	}
	return 0;
}

bool ParseSchedule(const TArray<TSharedPtr<FJsonValue>>& Rows, FSchedule& Out, FString& Error)
{
	Out = FSchedule();
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FString Activity;
		double From = 0.0, To = 0.0, Agents = 0.0;
		if (!Rows[Index]->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("activity"), Activity) || !(*Row)->TryGetNumberField(TEXT("from"), From) ||
			!(*Row)->TryGetNumberField(TEXT("to"), To) || !(*Row)->TryGetNumberField(TEXT("agents"), Agents))
		{
			Error = FString::Printf(TEXT("schedule[%d] needs activity (a gameplay tag), from and to (hours, 0 to 24) and agents."), Index);
			return false;
		}
		if (From < 0.0 || From > 24.0 || To < 0.0 || To > 24.0 || Agents < 0.0 || Agents > 10000.0)
		{
			Error = FString::Printf(TEXT("schedule[%d]: from and to are hours from 0 to 24 and agents 0 to 10000 (got %g, %g, %g)."), Index, From, To, Agents);
			return false;
		}
		FRow Parsed;
		Parsed.Activity = FGameplayTag::RequestGameplayTag(FName(*Activity), false);
		if (!Parsed.Activity.IsValid())
		{
			Error = FString::Printf(TEXT("schedule[%d]: %s is no gameplay tag of this project (place_smart_objects registers the activities it gives slots)."), Index, *Activity);
			return false;
		}
		Parsed.From = Wrap(FMath::RoundToInt(From * 60.0));
		Parsed.To = Wrap(FMath::RoundToInt(To * 60.0));
		Parsed.Agents = FMath::RoundToInt(Agents);
		// The same minute at both ends is the whole day, which a row of seconds must not become.
		if (const double Hours = FMath::Fmod(To - From + 24.0, 24.0); Parsed.From == Parsed.To && Hours > 0.0 && Hours < 1.0)
		{
			Error = FString::Printf(TEXT("schedule[%d]: %g to %g is under a minute, the shortest a schedule holds (0 to 24, or the same hour twice, is the whole day)."), Index, From, To);
			return false;
		}
		Out.Rows.Add(Parsed);
	}
	if (Out.Rows.IsEmpty())
	{
		Error = TEXT("schedule is required: rows of {activity, from, to, agents}.");
		return false;
	}
	Split(Out);
	return true;
}
} // namespace McpCrowd
