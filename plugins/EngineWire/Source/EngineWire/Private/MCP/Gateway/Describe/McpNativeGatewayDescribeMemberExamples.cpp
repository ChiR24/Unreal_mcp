// Copyright (c) 2025 EngineWire Contributors
// The examples a member's describe shows (McpNativeGatewayDescribeMember.h).
#include "MCP/Gateway/Describe/McpNativeGatewayDescribeMember.h"

#include "Dom/JsonValue.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"

namespace
{
// The member a call by Action runs when no folded pin says: the member that kept the name (the family's own public
// action is one), else the member a call with no selector runs, which is the selector's default. Empty when the family
// requires the selector and Action names none.
FString MemberOfAction(const FMcpCapabilityRecord& Record, const FString& Action)
{
	for (const TPair<FString, FString>& Member : Record.DispatchByActions)
	{
		if (Member.Value.Equals(Action, ESearchCase::CaseSensitive)) return Member.Key;
	}
	FString Default;
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	const TSharedPtr<FJsonObject>* Body = nullptr;
	if (Record.InputSchema.IsValid() && Record.InputSchema->TryGetObjectField(TEXT("properties"), Properties) && Properties &&
		(*Properties)->TryGetObjectField(Record.DispatchBySelector, Body) && Body)
	{
		(*Body)->TryGetStringField(TEXT("default"), Default);
	}
	return Default;
}

// An example's input as a call sends it. A record keeps each example under the action it was recorded with, and that
// action is not a parameter: the call names its own, and another one inside params is refused. So the call is what a
// folded old name pins, then the example's own parameters, and for a family the member the action meant under the
// selector. OutMember is that member, empty when the example names none.
TSharedPtr<FJsonObject> CallOf(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Input, FString& OutMember)
{
	TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
	FString Action;
	Input->TryGetStringField(TEXT("action"), Action);
	for (const FMcpLegacyPair& Pair : Record.LegacyPairs)
	{
		if (Pair.IsFolded() && Pair.Action.Equals(Action, ESearchCase::CaseSensitive)) Call->Values = Pair.FoldedPins->Values;
	}
	for (const auto& Field : Input->Values)
	{
		const FString Key = McpJsonKey(Field.Key);
		if (!Key.Equals(TEXT("action"), ESearchCase::CaseSensitive) && !Key.Equals(TEXT("subAction"), ESearchCase::CaseSensitive)) Call->SetField(Key, Field.Value);
	}
	OutMember.Reset();
	const FString& Selector = Record.DispatchBySelector;
	if (!Selector.IsEmpty() && !Call->TryGetStringField(Selector, OutMember) && !Action.IsEmpty())
	{
		OutMember = MemberOfAction(Record, Action);
		if (!OutMember.IsEmpty()) Call->SetStringField(Selector, OutMember);
	}
	return Call;
}

// How much an example says of what the call answers with.
int32 AnswerFields(const TSharedPtr<FJsonObject>& Example)
{
	const TSharedPtr<FJsonObject>* Output = nullptr;
	return Example.IsValid() && Example->TryGetObjectField(TEXT("output"), Output) && Output ? (*Output)->Values.Num() : 0;
}
} // namespace

TArray<TSharedPtr<FJsonValue>> McpExampleCalls(const FMcpCapabilityRecord& Record)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	TArray<TSharedRef<FJsonValueObject>> Calls;   // each shown example's input, in step with Out
	for (const TSharedPtr<FJsonValue>& Each : Record.Examples)
	{
		const TSharedPtr<FJsonObject>* Example = nullptr;
		const TSharedPtr<FJsonObject>* Input = nullptr;
		if (!Each.IsValid() || !Each->TryGetObject(Example) || !Example || !(*Example)->TryGetObjectField(TEXT("input"), Input) || !Input) continue;
		FString Member;
		const TSharedRef<FJsonValueObject> Sent = MakeShared<FJsonValueObject>(CallOf(Record, *Input, Member));
		TSharedPtr<FJsonObject> Shown = MakeShared<FJsonObject>();
		Shown->Values = (*Example)->Values;
		Shown->SetObjectField(TEXT("input"), Sent->AsObject());
		const int32 Same = Calls.IndexOfByPredicate([&Sent](const TSharedRef<FJsonValueObject>& Had) { return FJsonValue::CompareEqual(*Had, *Sent); });
		if (Same == INDEX_NONE)
		{
			Out.Add(MakeShared<FJsonValueObject>(Shown));
			Calls.Add(Sent);
		}
		// One call shown twice: the example that says more of what it answers with stays.
		else if (AnswerFields(Shown) > AnswerFields(Out[Same]->AsObject()))
		{
			Out[Same] = MakeShared<FJsonValueObject>(Shown);
		}
	}
	return Out;
}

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
		// An example names its member by the selector, else by the action it was recorded under (CallOf).
		FString Of;
		const TSharedPtr<FJsonObject> Call = CallOf(Record, *Input, Of);
		if (!Of.IsEmpty() && !Of.Equals(Value, ESearchCase::CaseSensitive)) continue;
		// An example that names no member is this one's only when it sends nothing the member does not read.
		bool bReadsAll = true;
		for (const auto& Field : Call->Values)
		{
			const TArray<FString>* Variants = Record.DispatchByDeclaredBy.Find(McpJsonKey(Field.Key));
			bReadsAll = bReadsAll && (!Variants || Variants->Contains(Value));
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
