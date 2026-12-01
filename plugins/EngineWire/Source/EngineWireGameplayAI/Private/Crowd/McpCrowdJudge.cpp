// Copyright (c) 2025 EngineWire Contributors

#include "Crowd/McpCrowdJudge.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

namespace McpCrowd::Judging
{
void Report(TArray<TSharedPtr<FJsonValue>>& Problems, const TCHAR* Check, const FFinding& Found, const FString& Text)
{
	if (!Found.Count)
	{
		return;
	}
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("check"), Check);
	Out->SetNumberField(TEXT("count"), Found.Count);
	Out->SetStringField(TEXT("text"), Text);
	Out->SetArrayField(TEXT("at"), Found.At);
	Problems.Add(MakeShared<FJsonValueObject>(Out));
}

FSiteOptions SiteOptions(const TSharedPtr<FJsonObject>& Payload, double DefaultWalk)
{
	FSiteOptions Options;
	const TArray<TSharedPtr<FJsonValue>>* Objects = nullptr;
	if (Payload->TryGetArrayField(TEXT("objects"), Objects))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Objects)
		{
			Options.Objects.Add(Each->AsString());
		}
	}
	Options.RadiusCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("agentRadiusCm"), 0.0), 0.0, 500.0);
	Options.HalfHeightCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("agentHalfHeightCm"), 0.0), 0.0, 500.0);
	Options.WalkCmS = FMath::Clamp(GetJsonNumberField(Payload, TEXT("walkSpeedCmS"), DefaultWalk), 10.0, 5000.0);
	return Options;
}

FString Hour(int32 Minute)
{
	return FString::Printf(TEXT("%02d:%02d"), (Minute / 60) % 24, Minute % 60);
}

void JudgeWalks(const FSchedule& Schedule, const TArray<TArray<double>>& Walk, const TArray<double>& WrapWalk, const TArray<FVector>& To,
	int32 Periods, double SecondsPerHour, double ArrivePercent, int32 StartPeriod, FFinding& Unreachable, FFinding& Late, double& Worst,
	double& Total, TArray<TSharedPtr<FJsonValue>>& PeriodRows, const TArray<TArray<int32>>* Short)
{
	Worst = 0.0;
	Total = 0.0;
	const int32 Agents = WrapWalk.Num();
	for (int32 P = 0; P < Periods; ++P)
	{
		const FPeriod& Period = Schedule.Periods[P];
		const double Allowed = ArrivePercent / 100.0 * Period.Minutes / 60.0 * SecondsPerHour;
		double PeriodWorst = 0.0;
		for (int32 A = 0; A < Agents; ++A)
		{
			const double Seconds = Walk[P][A];
			const FVector Where = To[A * Periods + P];
			const FString Who = FString::Printf(TEXT("agent %d at %s"), A, *Hour(Period.From));
			if (Seconds < 0.0)
			{
				Unreachable.Add(Where, Who);
				continue;
			}
			PeriodWorst = FMath::Max(PeriodWorst, Seconds);
			Total += Seconds;
			if (Seconds > Allowed + 1e-6)
			{
				Late.Add(Where, FString::Printf(TEXT("%s: %.1f s of %.1f s"), *Who, Seconds, Allowed));
			}
		}
		// The first period's walk on later days starts from the last period's places.
		if (P == StartPeriod && Periods > 1)
		{
			for (int32 A = 0; A < Agents; ++A)
			{
				const FVector Where = To[A * Periods + P];
				if (WrapWalk[A] < 0.0)
				{
					Unreachable.Add(Where, FString::Printf(TEXT("agent %d at %s, the day after"), A, *Hour(Period.From)));
				}
				else
				{
					PeriodWorst = FMath::Max(PeriodWorst, WrapWalk[A]);
					if (WrapWalk[A] > Allowed + 1e-6)
					{
						Late.Add(Where, FString::Printf(TEXT("agent %d at %s, the day after: %.1f s of %.1f s"), A, *Hour(Period.From), WrapWalk[A], Allowed));
					}
				}
			}
		}
		Worst = FMath::Max(Worst, PeriodWorst);
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("from"), Hour(Period.From));
		Row->SetStringField(TEXT("to"), Hour(Period.From + Period.Minutes));
		const TSharedPtr<FJsonObject> Demand = MakeShared<FJsonObject>();
		for (int32 K = 0; K < Schedule.Activities.Num(); ++K)
		{
			if (Period.Demand[K])
			{
				Demand->SetNumberField(Schedule.Activities[K].ToString(), Period.Demand[K]);
			}
		}
		Row->SetObjectField(TEXT("demand"), Demand);
		if (Short)
		{
			const TSharedPtr<FJsonObject> Missing = MakeShared<FJsonObject>();
			for (int32 K = 0; K < Schedule.Activities.Num() && K < (*Short)[P].Num(); ++K)
			{
				if ((*Short)[P][K])
				{
					Missing->SetNumberField(Schedule.Activities[K].ToString(), (*Short)[P][K]);
				}
			}
			Row->SetObjectField(TEXT("short"), Missing);
		}
		Row->SetNumberField(TEXT("worstWalkSeconds"), Round(PeriodWorst));
		Row->SetNumberField(TEXT("allowedSeconds"), Round(Allowed));
		PeriodRows.Add(MakeShared<FJsonValueObject>(Row));
	}
}
} // namespace McpCrowd::Judging
