// Copyright (c) 2025 EngineWire Contributors
// See McpSearchMember.h.
#include "MCP/Gateway/Search/McpSearchMember.h"

#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/Search/McpSearchWordCache.h"

FString McpRequestedMember(const FMcpCapabilityRecord& Record, const TArray<FString>& ContentWords)
{
	if (Record.DispatchBySelector.IsEmpty() || ContentWords.Num() == 0) return FString();
	// Words every member answers to: the family's own name, its domain and its family. Each list is copied: the
	// word cache's reference lasts until the next call.
	TArray<FString> Shared = McpSearchWordsOf(McpLastDottedSegment(Record.Id)).Words;
	Shared.Append(McpSearchWordsOf(Record.Domain).Words);
	Shared.Append(McpSearchWordsOf(Record.Family).Words);
	TArray<FString> Values;
	TArray<TArray<FString>> Actions;
	for (const TPair<FString, FString>& Member : Record.DispatchByActions)
	{
		Values.Add(Member.Key);
		Actions.Add(McpSearchWordsOf(Member.Value).Words);
	}
	// Whether Other holds every word that is Named's own (past its verb, beyond the family's words).
	const auto HoldsOwnOf = [&Shared](const TArray<FString>& Other, const TArray<FString>& Named)
	{
		for (int32 At = 1; At < Named.Num(); ++At)
		{
			if (!Shared.Contains(Named[At]) && !Other.Contains(Named[At])) return false;
		}
		return true;
	};
	int32 Best = INDEX_NONE;
	int32 BestWeight = 0;
	bool bTied = false;
	for (int32 Index = 0; Index < Actions.Num(); ++Index)
	{
		const TArray<FString>& Named = Actions[Index];
		int32 Held = 0;
		int32 Own = 0;
		bool bBeyondVerb = false;
		for (const FString& Asked : ContentWords)
		{
			if (!Named.Contains(Asked)) continue;
			++Held;
			Own += Shared.Contains(Asked) ? 0 : 1;
			bBeyondVerb = bBeyondVerb || Asked != Named[0];
		}
		// Every word of its own past the verb must be asked for: "script" alone is not add_construction_script.
		if (Own == 0 || !bBeyondVerb || !HoldsOwnOf(ContentWords, Named)) continue;
		// Words another member holds too name that member only with its verb: "move a vertex" is not append_vertex.
		bool bAlone = true;
		for (int32 Other = 0; Other < Actions.Num(); ++Other) bAlone = bAlone && (Other == Index || !HoldsOwnOf(Actions[Other], Named));
		if (!bAlone && !ContentWords.Contains(Named[0])) continue;
		// Its own words first, then every word it holds.
		const int32 Weight = Own * 64 + Held;
		bTied = Weight == BestWeight ? true : Weight > BestWeight ? false : bTied;
		if (Weight > BestWeight)
		{
			Best = Index;
			BestWeight = Weight;
		}
	}
	const FString* Action = Best != INDEX_NONE && !bTied ? Record.DispatchByActions.Find(Values[Best]) : nullptr;
	return Action && !Action->Equals(McpCapabilityPublicAction(Record), ESearchCase::CaseSensitive) ? Values[Best] : FString();
}

void McpPointRowAtMember(FJsonObject& Row, const FMcpCapabilityRecord& Record, const FString& Member)
{
	const FString* Action = Member.IsEmpty() ? nullptr : Record.DispatchByActions.Find(Member);
	const TSharedPtr<FJsonObject>* Next = nullptr;
	FString Operation;
	if (!Action || !Row.TryGetObjectField(TEXT("nextCall"), Next) || !Next || !(*Next)->TryGetStringField(TEXT("operation"), Operation) ||
		Operation != TEXT("describe"))
	{
		return;
	}
	(*Next)->RemoveField(TEXT("capability"));
	(*Next)->SetStringField(TEXT("tool"), Record.Parent);
	(*Next)->SetStringField(TEXT("action"), *Action);
}
