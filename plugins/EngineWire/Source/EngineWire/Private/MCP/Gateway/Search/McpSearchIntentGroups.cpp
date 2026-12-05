#include "MCP/Gateway/Search/McpSearchIntentFamilies.h"

#include "Dom/JsonObject.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"

namespace
{
constexpr int32 McpSearchIntentKeepPercent = 1;
}

// The page grouped by intent family: each family the ranking reached, in the order of its best row, with how many of
// the ranked records it holds, its best one, and the search that pages through that family alone. A caller (a small
// model above all) that sees the first rows answer the wrong verb picks the family instead of rewording. Only families
// whose best row scores within McpSearchIntentKeepPercent of the first row are listed, so a long tail of one-word hits
// does not turn the 12 choices back into a hundred.
TArray<TSharedPtr<FJsonValue>> McpSearchIntentGroups(const TArray<const FMcpCapabilityRecord*>& Ranked, const TArray<int32>& Scores,
	const FString& Query)
{
	struct FGroup
	{
		const FMcpCapabilityRecord* Best = nullptr;
		int32 BestRank = 0;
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
			Group.BestRank = Rank;
			Order.Add(Record.Intent);
		}
	}
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FString& Intent : Order)
	{
		const FGroup& Group = Groups[Intent];
		const FMcpIntentFamily* Family = McpFindIntentFamily(Intent);
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("intent"), Intent);
		if (Family) Row->SetStringField(TEXT("summary"), Family->Summary);
		Row->SetNumberField(TEXT("count"), Group.Count);
		Row->SetNumberField(TEXT("bestRank"), Group.BestRank);
		Row->SetStringField(TEXT("best"), Group.Best->Id);
		TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("search"), FString(), FString(), FString());
		Next->SetStringField(TEXT("query"), Query);
		Next->SetStringField(TEXT("intent"), Intent);
		Row->SetObjectField(TEXT("nextCall"), Next);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Rows;
}
