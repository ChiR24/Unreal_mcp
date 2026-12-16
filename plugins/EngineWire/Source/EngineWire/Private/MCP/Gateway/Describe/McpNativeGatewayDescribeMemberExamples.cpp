// Copyright (c) 2025 EngineWire Contributors
// The examples a member's describe shows (McpNativeGatewayDescribeMember.h).
#include "MCP/Gateway/Describe/McpNativeGatewayDescribeMember.h"

#include "Dom/JsonValue.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"

namespace
{
// The member a call by Action runs: the selector value a folded old name pins (stop_pie: stop), the member that kept
// the name (the family's own public action is one), else the member a call with no selector runs, which is the
// selector's default. Empty when the family requires the selector and Action names none.
FString MemberOfAction(const FMcpCapabilityRecord& Record, const FString& Action)
{
	const FString& Selector = Record.DispatchBySelector;
	FString Named;
	for (const FMcpLegacyPair& Pair : Record.LegacyPairs)
	{
		if (Pair.IsFolded() && Pair.Action.Equals(Action, ESearchCase::CaseSensitive) && Pair.FoldedPins->TryGetStringField(Selector, Named)) return Named;
	}
	for (const TPair<FString, FString>& Member : Record.DispatchByActions)
	{
		if (Member.Value.Equals(Action, ESearchCase::CaseSensitive)) return Member.Key;
	}
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	const TSharedPtr<FJsonObject>* Body = nullptr;
	if (Record.InputSchema.IsValid() && Record.InputSchema->TryGetObjectField(TEXT("properties"), Properties) && Properties &&
		(*Properties)->TryGetObjectField(Selector, Body) && Body)
	{
		(*Body)->TryGetStringField(TEXT("default"), Named);
	}
	return Named;
}
} // namespace

TArray<TSharedPtr<FJsonValue>> McpMemberExamples(
	const TArray<TSharedPtr<FJsonValue>>* Family, const FMcpCapabilityRecord& Record, const FString& Value)
{
	const FString& Selector = Record.DispatchBySelector;
	TArray<TSharedPtr<FJsonValue>> Own;
	TArray<TSharedRef<FJsonValueObject>> Calls;   // each shown example's input, to leave out a second example of one call
	const auto Shown = [&Calls](const TSharedRef<FJsonValueObject>& Call)
	{
		return Calls.ContainsByPredicate([&Call](const TSharedRef<FJsonValueObject>& Had) { return FJsonValue::CompareEqual(*Had, *Call); });
	};
	static const TArray<TSharedPtr<FJsonValue>> None;
	for (const TSharedPtr<FJsonValue>& Each : Family ? *Family : None)
	{
		const TSharedPtr<FJsonObject>* Example = nullptr;
		const TSharedPtr<FJsonObject>* Input = nullptr;
		if (!Each.IsValid() || !Each->TryGetObject(Example) || !Example || !(*Example)->TryGetObjectField(TEXT("input"), Input) || !Input) continue;
		// An example names its member by the selector, else by the action it was recorded under.
		FString Of;
		FString Action;
		if (!(*Input)->TryGetStringField(Selector, Of) && (*Input)->TryGetStringField(TEXT("action"), Action)) Of = MemberOfAction(Record, Action);
		if (!Of.IsEmpty() && !Of.Equals(Value, ESearchCase::CaseSensitive)) continue;
		// The call as this contract's nextCall sends it: the member pinned by the selector and no action, which names
		// the family there, so an action of the member's own inside params is refused. An example that names no
		// member is this one's only when it sends nothing the member does not read.
		TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
		bool bReadsAll = true;
		for (const auto& Field : (*Input)->Values)
		{
			const FString Key = McpJsonKey(Field.Key);
			if (Key.Equals(TEXT("action"), ESearchCase::CaseSensitive) || Key.Equals(TEXT("subAction"), ESearchCase::CaseSensitive)) continue;
			const TArray<FString>* Variants = Record.DispatchByDeclaredBy.Find(Key);
			bReadsAll = bReadsAll && (!Variants || Variants->Contains(Value));
			Call->SetField(Key, Field.Value);
		}
		Call->SetStringField(Selector, Value);
		const TSharedRef<FJsonValueObject> Sent = MakeShared<FJsonValueObject>(Call);
		if (!bReadsAll || Shown(Sent)) continue;
		TSharedPtr<FJsonObject> Mine = MakeShared<FJsonObject>();
		Mine->Values = (*Example)->Values;
		Mine->SetObjectField(TEXT("input"), Call);
		Own.Add(MakeShared<FJsonValueObject>(Mine));
		Calls.Add(Sent);
	}
	// The example its own record wrote (routing.dispatchBy.examples) goes first, unless one already shows that call.
	const TSharedPtr<FJsonObject>* Written = nullptr;
	if (Record.DispatchByExamples.IsValid() && Record.DispatchByExamples->TryGetObjectField(Value, Written) && Written)
	{
		TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
		Call->Values = (*Written)->Values;
		Call->SetStringField(Selector, Value);
		if (!Shown(MakeShared<FJsonValueObject>(Call)))
		{
			TSharedPtr<FJsonObject> First = MakeShared<FJsonObject>();
			First->SetObjectField(TEXT("input"), Call);
			Own.Insert(MakeShared<FJsonValueObject>(First), 0);
		}
	}
	return Own;
}
