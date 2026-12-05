// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Crowd/McpCrowd.h"
#include "FlowField/McpFlowFieldNav.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

// What the crowd verifiers share: findings and their report rows, the options a survey takes from a request, and the
// judging of a day's walks and of a stored plan.
namespace McpCrowd::Judging
{
struct FFinding
{
	int32 Count = 0;
	TArray<TSharedPtr<FJsonValue>> At;
	void Add(const FVector& Where, const FString& What = FString())
	{
		if (At.Num() < 64)
		{
			const TSharedPtr<FJsonObject> Entry = McpFlowFieldNav::Spot(Where);
			if (!What.IsEmpty())
			{
				Entry->SetStringField(TEXT("what"), What);
			}
			At.Add(MakeShared<FJsonValueObject>(Entry));
		}
		++Count;
	}
};

/** A problem row (check, count, text, at), when Found has any. */
void Report(TArray<TSharedPtr<FJsonValue>>& Problems, const TCHAR* Check, const FFinding& Found, const FString& Text);

inline double Round(double Value, double Step = 0.1)
{
	return FMath::RoundToDouble(Value / Step) / (1.0 / Step);  // divided, so 63 / 10 is the double nearest 6.3
}

/** The survey's options from a request (objects, agentRadiusCm, agentHalfHeightCm, walkSpeedCmS). */
FSiteOptions SiteOptions(const TSharedPtr<FJsonObject>& Payload, double DefaultWalk);

/** hh:mm. */
FString Hour(int32 Minute);

/** The walks of a day (Walk[period][agent], and WrapWalk back into StartPeriod) judged against the periods: unreachable
 *  and late, the slowest and total walk, and a row per period. */
void JudgeWalks(const FSchedule& Schedule, const TArray<TArray<double>>& Walk, const TArray<double>& WrapWalk, const TArray<FVector>& To,
	int32 Periods, double SecondsPerHour, double ArrivePercent, int32 StartPeriod, FFinding& Unreachable, FFinding& Late, double& Worst,
	double& Total, TArray<TSharedPtr<FJsonValue>>& PeriodRows, const TArray<TArray<int32>>* Short);

/** A stored plan on today's slots: its places (stale, double_booked), its walks (unreachable, late), the agents that
 *  follow it (unstaffed), and each period's activities staffed short of the schedule past what today's slots allow
 *  (BestShort: the best plan's shortfall; understaffed). */
void JudgeStored(UWorld* World, AActor* PlanActor, const FStored& Stored, FSite& Site, int32 StartPeriod, double SecondsPerHour, double ArrivePercent,
	FFinding& Unreachable, FFinding& Late, FFinding& Stale, FFinding& DoubleBooked, FFinding& Unstaffed, double& Worst, double& Total,
	TArray<TSharedPtr<FJsonValue>>& PeriodRows, const TArray<TArray<int32>>& BestShort, FFinding& Understaffed);
} // namespace McpCrowd::Judging
