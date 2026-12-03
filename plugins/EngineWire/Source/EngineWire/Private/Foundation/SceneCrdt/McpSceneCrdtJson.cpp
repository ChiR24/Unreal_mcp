// Copyright (c) 2025 EngineWire Contributors
//
// Operations of the replicated scene graph (McpSceneCrdt.h) as JSON, to keep on disk and send between copies.

#include "Foundation/SceneCrdt/McpSceneCrdt.h"

namespace McpSceneCrdt
{
namespace
{
const TCHAR* const KindNames[] = {TEXT("add"), TEXT("remove"), TEXT("move"), TEXT("set")};
}

TSharedPtr<FJsonObject> ToJson(const FOp& Op)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("op"), KindNames[uint8(Op.Kind)]);
	// The counter as text: a JSON number holds integers exactly only up to 2^53.
	Out->SetStringField(TEXT("counter"), FString::Printf(TEXT("%llu"), Op.Stamp.Counter));
	Out->SetStringField(TEXT("replica"), Op.Stamp.Replica);
	Out->SetStringField(TEXT("node"), Op.Node);
	if (Op.Kind == EOp::Move)
	{
		Out->SetStringField(TEXT("parent"), Op.Parent);
	}
	if (Op.Kind == EOp::Set)
	{
		Out->SetStringField(TEXT("key"), Op.Key);
		Out->SetStringField(TEXT("value"), Op.Value);
	}
	if (Op.Kind == EOp::Remove)
	{
		TArray<TSharedPtr<FJsonValue>> Observed;
		for (const FString& Tag : Op.Observed)
		{
			Observed.Add(MakeShared<FJsonValueString>(Tag));
		}
		Out->SetArrayField(TEXT("observed"), Observed);
	}
	return Out;
}

bool FromJson(const TSharedPtr<FJsonObject>& Json, FOp& Out)
{
	FString Kind, Counter;
	if (!Json.IsValid() || !Json->TryGetStringField(TEXT("op"), Kind) || !Json->TryGetStringField(TEXT("counter"), Counter)
		|| !Json->TryGetStringField(TEXT("replica"), Out.Stamp.Replica) || !Json->TryGetStringField(TEXT("node"), Out.Node))
	{
		return false;
	}
	int32 Index = INDEX_NONE;
	for (int32 At = 0; At < UE_ARRAY_COUNT(KindNames); ++At)
	{
		Index = Kind == KindNames[At] ? At : Index;
	}
	if (Index == INDEX_NONE || Counter.IsEmpty() || !Counter.IsNumeric())
	{
		return false;
	}
	Out.Kind = EOp(Index);
	Out.Stamp.Counter = FCString::Strtoui64(*Counter, nullptr, 10);
	Json->TryGetStringField(TEXT("parent"), Out.Parent);
	Json->TryGetStringField(TEXT("key"), Out.Key);
	Json->TryGetStringField(TEXT("value"), Out.Value);
	const TArray<TSharedPtr<FJsonValue>>* Observed = nullptr;
	if (Json->TryGetArrayField(TEXT("observed"), Observed))
	{
		for (const TSharedPtr<FJsonValue>& Tag : *Observed)
		{
			Out.Observed.Add(Tag->AsString());
		}
	}
	return true;
}
} // namespace McpSceneCrdt
