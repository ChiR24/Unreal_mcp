// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/Reprove/McpReproveStore.h"

#include "Domains/Scripts/McpRecipeInduce.h"
#include "Domains/SystemControl/Reprove/McpReprove.h"

namespace McpReprove
{
TMap<FString, TMap<FString, FBaseline>>& Baselines()
{
	static TMap<FString, TMap<FString, FBaseline>> All;
	return All;
}

TArray<FWanted> Wanted(const FString& Identity, const TSharedPtr<FJsonObject>& Payload)
{
	TArray<FWanted> Out;
	const TArray<TSharedPtr<FJsonValue>>* Named = nullptr;
	if (Payload.IsValid() && Payload->TryGetArrayField(TEXT("audits"), Named) && Named->Num() > 0)
	{
		for (const TSharedPtr<FJsonValue>& Each : *Named)
		{
			const TSharedPtr<FJsonObject>* Call = nullptr;
			FWanted& Want = Out.AddDefaulted_GetRef();
			// An entry that is not an object stays a row with no capability (refused as such), never one with no params.
			Want.Params = MakeShared<FJsonObject>();
			if (Each.IsValid() && Each->TryGetObject(Call))
			{
				(*Call)->TryGetStringField(TEXT("capability"), Want.Capability);
				const TSharedPtr<FJsonObject>* Params = nullptr;
				if ((*Call)->TryGetObjectField(TEXT("params"), Params) && Params->IsValid())
				{
					Want.Params = *Params;
				}
			}
		}
		return Out;
	}
	if (const TMap<FString, FBaseline>* Mine = Baselines().Find(Identity))
	{
		for (const TPair<FString, FBaseline>& Each : *Mine)
		{
			Out.Add({Each.Value.Capability, Each.Value.Params});
		}
	}
	for (const McpRecipeInduce::FCall& Call : McpRecipeInduce::Recent(Identity))
	{
		FString Action;
		Call.Capability.Split(TEXT("."), nullptr, &Action, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
		if (FindFootprint(Action.IsEmpty() ? Call.Capability : Action))
		{
			Out.Add({Call.Capability, Call.Params.IsValid() ? Call.Params : MakeShared<FJsonObject>(), Findings(Call.Data), Call.Data.IsValid()});
		}
	}
	return Out;
}
} // namespace McpReprove
