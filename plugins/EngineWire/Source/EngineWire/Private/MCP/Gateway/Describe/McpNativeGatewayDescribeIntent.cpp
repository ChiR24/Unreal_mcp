// McpNativeGatewayDescribeIntent.cpp — describe's intent families: the 12 listed first, and one family's capabilities
// (Search/McpSearchIntentFamilies.h).
#include "MCP/Gateway/McpNativeGatewayDescribe.h"
#include "MCP/Gateway/Availability/McpCapabilitySwitches.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "MCP/Gateway/Describe/McpNativeGatewayDescribeListing.h"
#include "MCP/Gateway/Search/McpSearchIntentFamilies.h"

// The 12 intent families with what each covers, how many capabilities it holds and the describe that lists them: the
// first choice describe offers, ahead of the domains.
TArray<TSharedPtr<FJsonValue>> McpDescribeIntentRows(const FMcpCapabilityStore& Store)
{
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FMcpIntentFamily& Family : McpIntentFamilies())
	{
		int32 Count = 0;
		TArray<FString> Parents;
		for (const FMcpCapabilityRecord& Record : Store.GetRecords())
		{
			if (!McpIsListed(Record) || !Record.Intent.Equals(Family.Id, ESearchCase::CaseSensitive)) continue;
			++Count;
			Parents.AddUnique(Record.Parent);
		}
		Parents.Sort();
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("intent"), Family.Id);
		Row->SetStringField(TEXT("summary"), Family.Summary);
		Row->SetNumberField(TEXT("capabilityCount"), Count);
		Row->SetArrayField(TEXT("parentTools"), McpHandlerUtils::ToJsonStringArray(Parents));
		TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("describe"), FString(), FString(), FString());
		Next->SetStringField(TEXT("intent"), Family.Id);
		Row->SetObjectField(TEXT("nextCall"), Next);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Rows;
}

// One intent family's capabilities, by domain and then id, paged as a family listing is.
TSharedPtr<FJsonObject> McpDescribeIntent(const FMcpCapabilityStore& Store, const FString& Intent, int32 Offset, int32 Limit,
	FMcpToolEnabledPredicate IsToolEnabled)
{
	const FMcpIntentFamily* Family = McpFindIntentFamily(Intent);
	if (!Family)
	{
		TArray<FString> Intents;
		for (const FMcpIntentFamily& Each : McpIntentFamilies()) Intents.Add(Each.Id);
		TSharedPtr<FJsonObject> Error = GatewayError(TEXT("describe"), TEXT("UNKNOWN_INTENT"),
			FString::Printf(TEXT("Unknown intent '%s'. The intent families: %s."), *Intent, *FString::Join(Intents, TEXT(", "))));
		Error->SetArrayField(TEXT("suggestions"), McpHandlerUtils::ToJsonStringArray(GatewayClosestMatches(Intent, Intents, 3)));
		Error->SetObjectField(TEXT("nextCall"), McpDescribeListing::BrowseCall(FString(), FString()));
		return Error;
	}
	TArray<const FMcpCapabilityRecord*> Records;
	for (const FMcpCapabilityRecord& Record : Store.GetRecords())
	{
		if (McpIsListed(Record) && Record.Intent.Equals(Intent, ESearchCase::CaseSensitive)) Records.Add(&Record);
	}
	Records.Sort([](const FMcpCapabilityRecord& L, const FMcpCapabilityRecord& R)
	{
		const int32 ByDomain = L.Domain.Compare(R.Domain, ESearchCase::CaseSensitive);
		return ByDomain != 0 ? ByDomain < 0 : L.Id.Compare(R.Id, ESearchCase::CaseSensitive) < 0;
	});
	TMap<FString, int32> PerDomain;
	for (const FMcpCapabilityRecord* Record : Records) ++PerDomain.FindOrAdd(Record->Domain);
	TArray<TSharedPtr<FJsonValue>> Domains;
	for (const FString& Domain : McpDistinctSorted(Records, [](const FMcpCapabilityRecord& R) -> FString { return R.Domain; }))
	{
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("domain"), Domain);
		Row->SetNumberField(TEXT("capabilityCount"), PerDomain[Domain]);
		Domains.Add(MakeShared<FJsonValueObject>(Row));
	}
	bool bHasMore = false;
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FMcpCapabilityRecord* Record : McpDescribeListing::ListingPage(Records, Offset, Limit, bHasMore))
	{
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("capability"), Record->Id);
		Row->SetStringField(TEXT("parentTool"), Record->Parent);
		Row->SetStringField(TEXT("action"), McpCapabilityPublicAction(*Record));
		Row->SetStringField(TEXT("domain"), Record->Domain);
		Row->SetStringField(TEXT("summary"), McpOneLineSummary(Record->Summary));
		Row->SetStringField(TEXT("effect"), Record->Effect);
		Row->SetStringField(TEXT("availability"), !IsToolEnabled(Record->Parent) ? TEXT("disabled")
			: McpRunsOnThisEngine(*Record) ? TEXT("available") : TEXT("unavailable"));
		const TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("describe"), FString(), FString(), FString());
		Next->SetStringField(TEXT("capability"), Record->Id);
		Row->SetObjectField(TEXT("nextCall"), Next);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	TSharedPtr<FJsonObject> Out = McpDescribeListing::BrowseEnvelope(TEXT("intent"), Store);
	Out->SetStringField(TEXT("intent"), Intent);
	Out->SetStringField(TEXT("summary"), Family->Summary);
	Out->SetArrayField(TEXT("domains"), Domains);
	McpDescribeListing::SetListing(Out, TEXT("capabilities"), TEXT("capability"), Rows, Records.Num(), Offset, Limit, bHasMore);
	TSharedPtr<FJsonObject> Search = GatewayBuildNextCall(TEXT("search"), FString(), FString(), FString());
	Search->SetStringField(TEXT("intent"), Intent);
	Out->SetObjectField(TEXT("search"), Search);
	Out->SetStringField(TEXT("message"), TEXT("Intent family capabilities. Search with this intent and a few words to rank them, or drill into a capability for its exact contract."));
	return Out;
}
