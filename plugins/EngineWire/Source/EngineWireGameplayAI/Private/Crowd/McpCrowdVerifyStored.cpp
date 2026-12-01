// Copyright (c) 2025 EngineWire Contributors

#include "Crowd/McpCrowdJudge.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Common/McpActorStore.h"
#include "EngineUtils.h"

namespace McpCrowd::Judging
{
void JudgeStored(UWorld* World, AActor* PlanActor, const FStored& Stored, FSite& Site, int32 StartPeriod, double SecondsPerHour, double ArrivePercent,
	FFinding& Unreachable, FFinding& Late, FFinding& Stale, FFinding& DoubleBooked, FFinding& Unstaffed, double& Worst, double& Total,
	TArray<TSharedPtr<FJsonValue>>& PeriodRows)
{
	const FSchedule& Schedule = Stored.Schedule;
	const int32 Periods = Schedule.Periods.Num();
	// The stored plan on today's slots: each place still a usable slot of its activity, one agent to a slot.
	const int32 Agents = Stored.Agents();
	for (int32 P = 0; P < Periods; ++P)
	{
		TMap<FIntVector, int32> Taken;
		for (int32 A = 0; A < Agents; ++A)
		{
			const int32 Cell = A * Periods + P;
			const FName Activity = Stored.Activities[Cell];
			if (Activity.IsNone())
			{
				continue;
			}
			const FVector Target = Stored.Targets[Cell];
			const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(Activity, false);
			const bool bThere = Site.Level.Slots.ContainsByPredicate([&](const McpSmartObjects::FSlot& Slot)
				{
					const int32 S = static_cast<int32>(&Slot - Site.Level.Slots.GetData());
					return Site.Unusable[S].IsEmpty() && FVector::Dist(Site.Stand[S], Target) < 30.0 && Tag.IsValid() && Slot.Activities.HasTag(Tag);
				});
			if (!bThere)
			{
				Stale.Add(Target, FString::Printf(TEXT("agent %d at %s, %s"), A, *Hour(Schedule.Periods[P].From), *Activity.ToString()));
			}
			const FIntVector Key(FMath::RoundToInt(Target.X / 10.0), FMath::RoundToInt(Target.Y / 10.0), FMath::RoundToInt(Target.Z / 10.0));
			if (int32* Other = Taken.Find(Key))
			{
				DoubleBooked.Add(Target, FString::Printf(TEXT("agents %d and %d at %s"), *Other, A, *Hour(Schedule.Periods[P].From)));
			}
			else
			{
				Taken.Add(Key, A);
			}
		}
	}
	// The stored walks.
	TArray<TArray<double>> Walk;
	Walk.SetNum(Periods);
	TArray<double> Wrap;
	Wrap.Init(0.0, Agents);
	for (int32 A = 0; A < Agents; ++A)
	{
		FVector Here = Stored.Homes[A];
		for (int32 Step = 0; Step < Periods; ++Step)
		{
			const int32 P = (StartPeriod + Step) % Periods;
			Walk[P].SetNum(Agents);
			const FVector There = Stored.Targets[A * Periods + P];
			const double Cm = Site.PathCm(Here, There);
			Walk[P][A] = Cm < 0.0 ? -1.0 : Cm / Site.WalkCmS;
			if (Cm >= 0.0)
			{
				Here = There;
			}
		}
		if (Periods > 1)
		{
			const double Cm = Site.PathCm(Here, Stored.Targets[A * Periods + StartPeriod]);
			Wrap[A] = Cm < 0.0 ? -1.0 : Cm / Site.WalkCmS;
		}
	}
	JudgeWalks(Schedule, Walk, Wrap, Stored.Targets, Periods, SecondsPerHour, ArrivePercent, StartPeriod, Unreachable, Late, Worst, Total, PeriodRows, nullptr);
	// The agents that follow this plan: each index once.
	TArray<int32> Seen;
	Seen.Init(0, Agents);
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		double Index = -1.0;
		if (*It == PlanActor || !McpActorStore::Number(*It, TEXT("CrowdIndex"), Index))
		{
			continue;
		}
		const FObjectPropertyBase* Ref = FindFProperty<FObjectPropertyBase>(It->GetClass(), TEXT("CrowdSchedule"));
		const UObject* Follows = Ref ? Ref->GetObjectPropertyValue_InContainer(*It) : nullptr;
		if ((Follows == nullptr || Follows == PlanActor) && Index >= 0 && Index < Agents)
		{
			++Seen[static_cast<int32>(Index)];
		}
	}
	for (int32 A = 0; A < Agents; ++A)
	{
		if (Seen[A] != 1)
		{
			Unstaffed.Add(Stored.Homes[A], FString::Printf(TEXT("agent %d: %d actors follow it"), A, Seen[A]));
		}
	}
}
} // namespace McpCrowd::Judging
