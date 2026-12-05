// McpNativeGatewayDescribeOverview.cpp — describe's listings and schema hygiene.
//
// The browse levels above one capability (catalog -> domain -> family) and the tool summary. describe {} used to
// answer UNKNOWN_TOOL although nothing else enumerated the canonical parents, then listed the 23 parents
// where it now lists domains; and every capability inputSchema leaked the envelope key `action` as a required
// parameter.
#include "MCP/Gateway/McpNativeGatewayDescribe.h"
#include "MCP/Gateway/Availability/McpCapabilitySwitches.h"
#include "MCP/Gateway/Describe/McpNativeGatewayDescribeListing.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "MCP/Registry/McpToolDefinition.h"
#include "MCP/Registry/McpToolRegistry.h"

namespace
{
// A functor, not a function: TFunctionRef keeps a pointer to the callable it is handed.
const auto RecordFamily = [](const FMcpCapabilityRecord& Record) -> FString { return Record.Family; };



// One domain's records, or one family's in it, in canonical id order.
TArray<const FMcpCapabilityRecord*> RecordsIn(const FMcpCapabilityStore& Store, const FString& Domain, const FString* Family)
{
	TArray<const FMcpCapabilityRecord*> Out;
	for (const FMcpCapabilityRecord& Record : Store.GetRecords())
	{
		if (McpIsListed(Record) && Record.Domain.Equals(Domain, ESearchCase::CaseSensitive) &&
			(!Family || Record.Family.Equals(*Family, ESearchCase::CaseSensitive))) Out.Add(&Record);
	}
	return Out;
}



TSharedPtr<FJsonObject> UnknownDomain(const FMcpCapabilityStore& Store, const FString& Domain)
{
	TSharedPtr<FJsonObject> Error = GatewayError(TEXT("describe"), TEXT("UNKNOWN_DOMAIN"),
		FString::Printf(TEXT("Unknown domain '%s'."), *Domain));
	Error->SetArrayField(TEXT("suggestions"), McpHandlerUtils::ToJsonStringArray(GatewayClosestMatches(Domain, Store.GetDomains(), 3)));
	Error->SetObjectField(TEXT("nextCall"), McpDescribeListing::BrowseCall(FString(), FString()));
	return Error;
}

TSharedPtr<FJsonObject> UnknownFamily(const FString& Domain, const FString& Family, const TArray<FString>& Families)
{
	TSharedPtr<FJsonObject> Error = GatewayError(TEXT("describe"), TEXT("UNKNOWN_FAMILY"),
		FString::Printf(TEXT("Unknown family '%s' in domain '%s'."), *Family, *Domain));
	Error->SetStringField(TEXT("domain"), Domain);
	Error->SetArrayField(TEXT("availableFamilies"), McpHandlerUtils::ToJsonStringArray(Families));
	Error->SetArrayField(TEXT("suggestions"), McpHandlerUtils::ToJsonStringArray(GatewayClosestMatches(Family, Families, 3)));
	Error->SetObjectField(TEXT("nextCall"), McpDescribeListing::BrowseCall(Domain, FString()));
	return Error;
}



TSharedPtr<FJsonObject> DescribeCatalog(const FMcpCapabilityStore& Store, int32 Offset, int32 Limit)
{
	const TArray<FString> Domains = Store.GetDomains();
	bool bHasMore = false;
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FString& Domain : McpDescribeListing::ListingPage(Domains, Offset, Limit, bHasMore))
	{
		const TArray<const FMcpCapabilityRecord*> Records = RecordsIn(Store, Domain, nullptr);
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("domain"), Domain);
		Row->SetNumberField(TEXT("capabilityCount"), Records.Num());
		Row->SetNumberField(TEXT("familyCount"), McpDistinctSorted(Records, RecordFamily).Num());
		Row->SetObjectField(TEXT("nextCall"), McpDescribeListing::BrowseCall(Domain, FString()));
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	TSharedPtr<FJsonObject> Out = McpDescribeListing::BrowseEnvelope(TEXT("catalog"), Store);
	Out->SetArrayField(TEXT("intents"), McpDescribeIntentRows(Store));
	McpDescribeListing::SetListing(Out, TEXT("domains"), TEXT("domain"), Rows, Domains.Num(), Offset, Limit, bHasMore);
	int32 Listed = 0;
	for (const FMcpCapabilityRecord& Record : Store.GetRecords()) Listed += McpIsListed(Record) ? 1 : 0;
	Out->SetNumberField(TEXT("capabilityCount"), Listed);
	Out->SetStringField(TEXT("message"), TEXT("The 12 intent families, then the catalog domains. Pick the intent your request is (describe it, or search with it), or drill into a domain to list its families, then a family to list capabilities."));
	return Out;
}

TSharedPtr<FJsonObject> DescribeDomain(const FMcpCapabilityStore& Store, const FString& Domain, int32 Offset, int32 Limit)
{
	const TArray<const FMcpCapabilityRecord*> Records = RecordsIn(Store, Domain, nullptr);
	if (Records.Num() == 0) return UnknownDomain(Store, Domain);
	const TArray<FString> Families = McpDistinctSorted(Records, RecordFamily);
	bool bHasMore = false;
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FString& Family : McpDescribeListing::ListingPage(Families, Offset, Limit, bHasMore))
	{
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("family"), Family);
		Row->SetNumberField(TEXT("capabilityCount"), RecordsIn(Store, Domain, &Family).Num());
		Row->SetObjectField(TEXT("nextCall"), McpDescribeListing::BrowseCall(Domain, Family));
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	TSharedPtr<FJsonObject> Out = McpDescribeListing::BrowseEnvelope(TEXT("domain"), Store);
	Out->SetStringField(TEXT("domain"), Domain);
	McpDescribeListing::SetListing(Out, TEXT("families"), TEXT("family"), Rows, Families.Num(), Offset, Limit, bHasMore);
	Out->SetStringField(TEXT("message"), TEXT("Domain families. Drill into a family to list its capabilities."));
	return Out;
}

TSharedPtr<FJsonObject> DescribeFamily(const FMcpCapabilityStore& Store, const FString& Domain, const FString& Family,
	int32 Offset, int32 Limit, FMcpToolEnabledPredicate IsToolEnabled)
{
	const TArray<const FMcpCapabilityRecord*> InDomain = RecordsIn(Store, Domain, nullptr);
	if (InDomain.Num() == 0) return UnknownDomain(Store, Domain);
	const TArray<const FMcpCapabilityRecord*> Records = RecordsIn(Store, Domain, &Family);
	if (Records.Num() == 0) return UnknownFamily(Domain, Family, McpDistinctSorted(InDomain, RecordFamily));
	bool bHasMore = false;
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FMcpCapabilityRecord* Record : McpDescribeListing::ListingPage(Records, Offset, Limit, bHasMore))
	{
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("capability"), Record->Id);
		Row->SetStringField(TEXT("parentTool"), Record->Parent);
		Row->SetStringField(TEXT("action"), McpCapabilityPublicAction(*Record));
		Row->SetStringField(TEXT("summary"), Record->Summary);
		Row->SetStringField(TEXT("effect"), Record->Effect);
		Row->SetStringField(TEXT("availability"), !IsToolEnabled(Record->Parent) ? TEXT("disabled")
			: McpRunsOnThisEngine(*Record) ? TEXT("available") : TEXT("unavailable"));
		const TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("describe"), FString(), FString(), FString());
		Next->SetStringField(TEXT("capability"), Record->Id);
		Row->SetObjectField(TEXT("nextCall"), Next);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	TSharedPtr<FJsonObject> Out = McpDescribeListing::BrowseEnvelope(TEXT("family"), Store);
	Out->SetStringField(TEXT("domain"), Domain);
	Out->SetStringField(TEXT("family"), Family);
	McpDescribeListing::SetListing(Out, TEXT("capabilities"), TEXT("capability"), Rows, Records.Num(), Offset, Limit, bHasMore);
	Out->SetStringField(TEXT("message"), TEXT("Family capabilities. Drill into a capability for its exact contract."));
	return Out;
}
}

TSharedPtr<FJsonObject> McpGatewayDescribeBrowse(
	const FMcpDiscoveryQuery& Input, const FMcpCapabilityStore& Store, FMcpToolEnabledPredicate IsToolEnabled)
{
	const int32 Limit = Input.bHasLimit ? FMath::Clamp(Input.Limit, 1, McpDescribeMaxLimit) : McpDescribeMaxLimit;
	const int32 Offset = FMath::Max(0, Input.Offset);
	if (Input.bHasIntent) return McpDescribeIntent(Store, Input.Intent, Offset, Limit, IsToolEnabled);
	if (Input.bHasFamily)
	{
		// A family without a domain belongs to the first domain, in name order, that has it (resolveDomainForFamily).
		FString Domain = Input.bHasDomain ? Input.Domain : FString();
		for (const FString& Candidate : Store.GetDomains())
		{
			if (Domain.IsEmpty() && RecordsIn(Store, Candidate, &Input.Family).Num() > 0) Domain = Candidate;
		}
		return Domain.IsEmpty() ? UnknownFamily(Domain, Input.Family, TArray<FString>())
			: DescribeFamily(Store, Domain, Input.Family, Offset, Limit, IsToolEnabled);
	}
	return Input.bHasDomain ? DescribeDomain(Store, Input.Domain, Offset, Limit) : DescribeCatalog(Store, Offset, Limit);
}

TSharedPtr<FJsonObject> McpGatewayToolSummary(
	const FString& Tool, const TArray<FString>& Actions, const FMcpDiscoveryQuery& Input, bool bEnabled)
{
	const FString Query = Input.Query.TrimStartAndEnd().ToLower();
	TArray<FString> Filtered;
	for (const FString& Action : Actions)
	{
		if (Query.IsEmpty() || Action.ToLower().Contains(Query, ESearchCase::CaseSensitive)) Filtered.Add(Action);
	}
	// Action names are short, so the whole list unless a page is asked for: limit stops at 50 and a parent can carry
	// more actions than one page.
	const int32 Limit = Input.bHasLimit ? FMath::Clamp(Input.Limit, 1, McpDescribeMaxLimit) : Filtered.Num();
	const int32 Offset = FMath::Max(0, Input.Offset);
	bool bHasMore = false;
	const TArray<FString> Paged = McpDescribeListing::ListingPage(Filtered, Offset, Limit, bHasMore);
	const FMcpToolDefinition* Definition = FMcpToolRegistry::Get().FindTool(Tool);
	auto Out = MakeShared<FJsonObject>();
	Out->SetBoolField(TEXT("success"), true);
	Out->SetStringField(TEXT("operation"), TEXT("describe"));
	Out->SetStringField(TEXT("tool"), Tool);
	Out->SetStringField(TEXT("category"), Definition ? Definition->GetCategory() : FString());
	Out->SetStringField(TEXT("description"), Definition ? Definition->GetDescription() : FString());
	Out->SetBoolField(TEXT("enabled"), bEnabled);
	McpDescribeListing::SetListing(Out, TEXT("actions"), TEXT("action"), McpHandlerUtils::ToJsonStringArray(Paged), Filtered.Num(), Offset, Limit, bHasMore);
	Out->SetStringField(TEXT("scope"), TEXT("tool"));
	Out->SetBoolField(TEXT("perActionSchemas"), false);
	const FString First = Paged.Num() > 0 ? Paged[0] : (Actions.Num() > 0 ? Actions[0] : FString());
	Out->SetObjectField(TEXT("drillDown"), GatewayBuildNextCall(TEXT("describe"), Tool, First, FString()));
	Out->SetObjectField(TEXT("browse"), GatewayBuildNextCall(TEXT("search"), Tool, FString(), FString()));
	Out->SetStringField(TEXT("message"), TEXT("Legacy parent-tool summary: action names only. To choose one, send the browse call (search filtered to this tool; add query words and read the row summaries), or drill into an action for its exact contract."));
	return Out;
}

TSharedPtr<FJsonObject> McpStripActionFromInputSchema(const TSharedPtr<FJsonObject>& Schema)
{
	if (!Schema.IsValid())
	{
		return Schema;
	}
	TSharedPtr<FJsonObject> Copy = MakeShared<FJsonObject>();
	Copy->Values = Schema->Values;
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (Copy->TryGetObjectField(TEXT("properties"), Properties) && Properties && (*Properties)->HasField(TEXT("action")))
	{
		TSharedPtr<FJsonObject> PropertiesCopy = MakeShared<FJsonObject>();
		PropertiesCopy->Values = (*Properties)->Values;
		PropertiesCopy->RemoveField(TEXT("action"));
		Copy->SetObjectField(TEXT("properties"), PropertiesCopy);
	}
	const TArray<TSharedPtr<FJsonValue>>* Required = nullptr;
	if (Copy->TryGetArrayField(TEXT("required"), Required) && Required)
	{
		TArray<TSharedPtr<FJsonValue>> Kept;
		for (const TSharedPtr<FJsonValue>& Value : *Required)
		{
			if (Value.IsValid() && Value->Type == EJson::String && Value->AsString() == TEXT("action"))
			{
				continue;
			}
			Kept.Add(Value);
		}
		Copy->SetArrayField(TEXT("required"), Kept);
	}
	return Copy;
}
