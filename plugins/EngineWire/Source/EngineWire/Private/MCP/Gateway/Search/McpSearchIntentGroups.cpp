#include "MCP/Gateway/Search/McpSearchIntentFamilies.h"

#include "Dom/JsonObject.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"

namespace
{
constexpr int32 McpSearchIntentKeepPercent = 1;
}

// The page grouped by intent family: each family the ranking reached, in the order of its best row, with how many of
// the ranked records it holds and its best one. A caller (a small model above all) that sees the first rows answer the
// wrong verb sends the same search with that intent instead of rewording. Three short fields: with what a family covers
// (describe's to say) and a ready-made search for each, the groups were 27 % of a reply, and nobody sent one in a week.
// Only families whose best row scores within McpSearchIntentKeepPercent of the first row are listed, so a long tail of
// one-word hits does not turn the 12 choices back into a hundred.
TArray<TSharedPtr<FJsonValue>> McpSearchIntentGroups(const TArray<const FMcpCapabilityRecord*>& Ranked, const TArray<int32>& Scores)
{
	struct FGroup
	{
		const FMcpCapabilityRecord* Best = nullptr;
		int32 Count = 0;
	};
	TMap<FString, FGroup> Groups;
	TArray<FString> Order;
	for (int32 Rank = 0; Rank < Ranked.Num(); ++Rank)
	{
		const FMcpCapabilityRecord& Record = *Ranked[Rank];
		if (Scores[Rank] * 100 < Scores[0] * McpSearchIntentKeepPercent) break;
		FGroup& Group = Groups.FindOrAdd(Record.Intent);
		if (Group.Count++ == 0)
		{
			Group.Best = &Record;
			Order.Add(Record.Intent);
		}
	}
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FString& Intent : Order)
	{
		const FGroup& Group = Groups[Intent];
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("intent"), Intent);
		Row->SetNumberField(TEXT("count"), Group.Count);
		Row->SetStringField(TEXT("best"), Group.Best->Id);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Rows;
}
