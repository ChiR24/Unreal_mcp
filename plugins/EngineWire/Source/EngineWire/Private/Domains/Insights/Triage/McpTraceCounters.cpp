// Copyright (c) 2025 EngineWire Contributors
//
// analyze_trace counters: named counters of a .utrace as Unreal Insights' Counters panel shows them (TraceServices'
// counter provider), for a measurement a script would otherwise export from the Insights application: a stats memory
// counter (STAT_TextureMemory2D, carried as the change since the trace began), the RHI's primitives and draws per frame.
// Each named counter answers its samples' count, first, last, min, max and mean, and its last 16 values in order.

#include "Domains/Insights/Triage/McpTriage.h"

#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Counters.h"

namespace McpTriage
{
namespace
{
constexpr int32 LastValues = 16;
}

void ReadCounters(const TraceServices::IAnalysisSession& Session, const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Result)
{
	const TArray<TSharedPtr<FJsonValue>>* Wanted = nullptr;
	if (!Payload->TryGetArrayField(TEXT("counters"), Wanted) || !Wanted || Wanted->IsEmpty())
	{
		return;
	}
	TMap<FString, TSharedPtr<FJsonObject>> Rows;
	for (const TSharedPtr<FJsonValue>& Name : *Wanted)
	{
		Rows.Add(Name->AsString().ToLower(), nullptr);
	}
	int32 Available = 0;
	TraceServices::ReadCounterProvider(Session).EnumerateCounters([&](uint32, const TraceServices::ICounter& Counter) {
		++Available;
		TSharedPtr<FJsonObject>* Row = Rows.Find(FString(Counter.GetName()).ToLower());
		if (!Row || Row->IsValid())
		{
			return;
		}
		TArray<double> Values;
		if (Counter.IsFloatingPoint())
		{
			Counter.EnumerateFloatValues(-DBL_MAX, DBL_MAX, true, [&Values](double, double Value) { Values.Add(Value); });
		}
		else
		{
			Counter.EnumerateValues(-DBL_MAX, DBL_MAX, true, [&Values](double, int64 Value) { Values.Add(double(Value)); });
		}
		TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetStringField(TEXT("counter"), Counter.GetName());
		Out->SetNumberField(TEXT("samples"), Values.Num());
		if (!Values.IsEmpty())
		{
			double Sum = 0.0;
			for (const double Value : Values)
			{
				Sum += Value;
			}
			Out->SetNumberField(TEXT("first"), Values[0]);
			Out->SetNumberField(TEXT("last"), Values.Last());
			Out->SetNumberField(TEXT("min"), FMath::Min(Values));
			Out->SetNumberField(TEXT("max"), FMath::Max(Values));
			Out->SetNumberField(TEXT("mean"), Sum / Values.Num());
			TArray<TSharedPtr<FJsonValue>> Tail;
			for (int32 At = FMath::Max(0, Values.Num() - LastValues); At < Values.Num(); ++At)
			{
				Tail.Add(MakeShared<FJsonValueNumber>(Values[At]));
			}
			Out->SetArrayField(TEXT("lastValues"), Tail);
		}
		*Row = Out;
	});
	TArray<TSharedPtr<FJsonValue>> Found, Missing;
	for (const TSharedPtr<FJsonValue>& Name : *Wanted)
	{
		const TSharedPtr<FJsonObject>& Row = Rows.FindChecked(Name->AsString().ToLower());
		if (Row.IsValid())
		{
			Found.Add(MakeShared<FJsonValueObject>(Row));
		}
		else
		{
			Missing.Add(MakeShared<FJsonValueString>(Name->AsString()));
		}
	}
	Result->SetArrayField(TEXT("counters"), Found);
	Result->SetArrayField(TEXT("countersMissing"), Missing);
	Result->SetNumberField(TEXT("countersInTrace"), Available);
}
} // namespace McpTriage
