#include "MCP/Gateway/McpNativeGatewayDescribe.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Core/Security/McpConsentLedger.h"
// McpNativeGatewayDescribe.cpp — capability describe for the unreal gateway.
//
// The levels below the browse listings (McpNativeGatewayDescribeOverview.cpp):
//   1. describe { tool }                -> parent summary + bounded action list
//   2. describe { tool, action }        -> that capability's EXACT contract
//   3. describe { tool, action, param } -> exactly one parameter's schema
//
// Level 2 returns the action-specific schema, not a tool union, so no response
// dumps unrelated parameters. Sourced only from the generated capability store:
// when it is unavailable the caller receives a typed startup error rather than
// substituted metadata.

#include "MCP/Gateway/Describe/McpNativeGatewayDescribeFamily.h"
#include "MCP/Gateway/Describe/McpNativeGatewayDescribeMember.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "MCP/Gateway/McpNativeGatewayFolding.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/Search/McpSearchPlanners.h"
#include "MCP/Execute/Request/McpFoldVariantRules.h"
#include "MCP/Gateway/Search/McpSearchSupport.h"

namespace
{
TSharedPtr<FJsonObject> SchemaProperties(const TSharedPtr<FJsonObject>& Schema)
{
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (Schema.IsValid() && Schema->TryGetObjectField(TEXT("properties"), Properties) && Properties)
	{
		return *Properties;
	}
	return MakeShared<FJsonObject>();
}

bool IsRequired(const TSharedPtr<FJsonObject>& Schema, const FString& Name)
{
	const TArray<TSharedPtr<FJsonValue>>* Required = nullptr;
	if (!Schema.IsValid() || !Schema->TryGetArrayField(TEXT("required"), Required) || !Required) return false;
	for (const TSharedPtr<FJsonValue>& Entry : *Required)
	{
		FString Value;
		if (Entry.IsValid() && McpHandlerUtils::TryGetJsonValueString(Entry, Value) && Value.Equals(Name, ESearchCase::CaseSensitive)) return true;
	}
	return false;
}

TArray<FString> ParameterNames(const TSharedPtr<FJsonObject>& Schema)
{
	TArray<FString> Names;
	// Held: with no properties the object is a fresh one the temporary alone owned, freed before the loop ran.
	const TSharedPtr<FJsonObject> Properties = SchemaProperties(Schema);
	for (const auto& Pair : Properties->Values)
	{
		// Both key types dereference to a null-terminated TCHAR buffer, so a view
		// compares without allocating on every supported engine version.
		const FStringView KeyView(*Pair.Key);
		if (KeyView.Equals(TEXT("action"), ESearchCase::CaseSensitive)) continue;
		if (KeyView.Equals(TEXT("subAction"), ESearchCase::CaseSensitive)) continue;
		Names.Add(FString(*Pair.Key));
	}
	Names.Sort([](const FString& L, const FString& R) { return L.Compare(R, ESearchCase::CaseSensitive) < 0; });
	return Names;
}

TSharedPtr<FJsonObject> ParameterSchema(const TSharedPtr<FJsonObject>& Schema, const FString& Name)
{
	const TSharedPtr<FJsonObject>* Property = nullptr;
	if (SchemaProperties(Schema)->TryGetObjectField(Name, Property) && Property) return *Property;
	return MakeShared<FJsonObject>();
}

TSharedPtr<FJsonObject> ParameterView(const TSharedPtr<FJsonObject>& Schema, const FString& Name)
{
	const TSharedPtr<FJsonObject> Body = ParameterSchema(Schema, Name);
	auto View = MakeShared<FJsonObject>();
	View->SetStringField(TEXT("name"), Name);
	View->SetBoolField(TEXT("required"), IsRequired(Schema, Name));
	FString Type;
	View->SetStringField(TEXT("type"), Body->TryGetStringField(TEXT("type"), Type) ? Type : TEXT("unknown"));
	FString Description;
	if (Body->TryGetStringField(TEXT("description"), Description))
	{
		View->SetStringField(TEXT("description"), Description);
	}
	const TArray<TSharedPtr<FJsonValue>>* EnumValues = nullptr;
	if (Body->TryGetArrayField(TEXT("enum"), EnumValues) && EnumValues)
	{
		View->SetArrayField(TEXT("enum"), *EnumValues);
	}
	return View;
}

// The variants of a folded family that read this parameter (none when all of them
// do): the union schema lists every variant's parameters, so a caller adding a
// slider could not tell minValue from isMarquee.
void SetVariants(const TSharedPtr<FJsonObject>& Out, const FMcpCapabilityRecord& Record, const FString& Name)
{
	if (const TArray<FString>* Variants = Record.DispatchByDeclaredBy.Find(Name))
	{
		Out->SetArrayField(TEXT("variants"), McpHandlerUtils::ToJsonStringArray(*Variants));
	}
	// A variant's own words for a parameter it shares with others by name but not by meaning (amount). Variants that say the
	// same are one entry ("add_node, remove_node"): over a third of these texts repeated the one before them.
	const TSharedPtr<FJsonObject>* OwnWords = nullptr;
	if (Record.DispatchByDescribedBy.IsValid() && Record.DispatchByDescribedBy->TryGetObjectField(Name, OwnWords) && OwnWords)
	{
		TMap<FString, FString> SaidBy;
		for (const auto& Each : (*OwnWords)->Values)
		{
			FString& Who = SaidBy.FindOrAdd(Each.Value->AsString());
			Who += (Who.IsEmpty() ? FString() : FString(TEXT(", "))) + McpJsonKey(Each.Key);
		}
		auto Grouped = MakeShared<FJsonObject>();
		for (const TPair<FString, FString>& Each : SaidBy) Grouped->SetStringField(Each.Value, Each.Key);
		Out->SetObjectField(TEXT("describedBy"), Grouped);
	}
	McpSetVariantRequirementViews(Out, Record, Name);
}


void SetObjectOrEmpty(const TSharedPtr<FJsonObject>& Out, const TCHAR* Field, const TSharedPtr<FJsonObject>& Value)
{
	Out->SetObjectField(Field, Value.IsValid() ? Value : MakeShared<FJsonObject>());
}

// The name the caller described the capability by, when it is not the one it answers to (an old folded name).
void SetMigratedFrom(const TSharedPtr<FJsonObject>& Out, const FMcpDiscoveryQuery& Input, const FMcpCapabilityRecord& Record)
{
	if (Input.Action.Equals(McpCapabilityPublicAction(Record), ESearchCase::CaseSensitive)) return;
	auto From = MakeShared<FJsonObject>();
	From->SetStringField(TEXT("tool"), Input.Tool);
	From->SetStringField(TEXT("action"), Input.Action);
	Out->SetObjectField(TEXT("migratedFrom"), From);
}


// One capability's contract, as describe answers it.
TSharedPtr<FJsonObject> CapabilityContract(
	const FMcpCapabilityRecord& Record, const FString& Tool, const FString& Revision, bool bAvailable)
{
	auto Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("action"), McpCapabilityPublicAction(Record));
	const TSharedPtr<FJsonObject> Availability = McpCapabilityAvailabilityView(Record, bAvailable);
	const bool bRunnable = Availability->GetStringField(TEXT("status")) == TEXT("available");
	Out->SetObjectField(TEXT("availability"), Availability);
	SetObjectOrEmpty(Out, TEXT("behavior"), Record.Behavior);
	Out->SetStringField(TEXT("capability"), Record.Id);
	Out->SetStringField(TEXT("catalogRevision"), Revision);
	if (const TSharedPtr<FJsonObject> Grant = McpDescribeConsentGrant(Record)) Out->SetObjectField(TEXT("consentGrant"), Grant);
	SetObjectOrEmpty(Out, TEXT("cost"), Record.Cost);
	Out->SetStringField(TEXT("domain"), Record.Domain);
	if (Record.Examples.Num() > 0)
	{
		Out->SetArrayField(TEXT("examples"), McpExampleCalls(Record));   // each input a call that can be sent as params
	}
	Out->SetStringField(TEXT("family"), Record.Family);
	Out->SetStringField(TEXT("intent"), Record.Intent);
	// The steps this engine plans and applies as one job, and the engines that plan this step (Search/McpSearchPlanners.h).
	if (Record.Composes.Num() > 0) Out->SetArrayField(TEXT("composes"), McpHandlerUtils::ToJsonStringArray(Record.Composes));
	const TArray<TSharedPtr<FJsonValue>> Planners =
		McpSearchPlanners::Rows(Record, FMcpCapabilityStore::Get(), FString(), TSet<FString>());
	if (Planners.Num() > 0) Out->SetArrayField(TEXT("planners"), Planners);
	SetObjectOrEmpty(Out, TEXT("inputSchema"), McpStripActionFromInputSchema(Record.InputSchema));

	Out->SetStringField(TEXT("message"),
		TEXT("Exact capability contract. inputSchema declares every parameter this action accepts."));
	// Use the same snapshot for guidance and runnable. A missing adapter cannot be fixed by retrying execute.
	if (!bAvailable) Out->SetObjectField(TEXT("nextCall"), GatewayEnableToolNextCall(Record.Parent));
	else if (bRunnable)
	{
		const TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("execute"), Tool, McpCapabilityPublicAction(Record), FString());
		Next->SetStringField(TEXT("capability"), Record.Id);
		Next->SetObjectField(TEXT("params"), MakeShared<FJsonObject>());
		Out->SetObjectField(TEXT("nextCall"), Next);
	}
	Out->SetStringField(TEXT("operation"), TEXT("describe"));
	SetObjectOrEmpty(Out, TEXT("outputSchema"), Record.OutputSchema);
	TArray<TSharedPtr<FJsonValue>> Parameters;
	for (const FString& Name : ParameterNames(Record.InputSchema))
	{
		const TSharedPtr<FJsonObject> View = ParameterView(Record.InputSchema, Name);
		SetVariants(View, Record, Name);
		Parameters.Add(MakeShared<FJsonValueObject>(View));
	}
	Out->SetArrayField(TEXT("parameters"), Parameters);
	Out->SetStringField(TEXT("parentTool"), Record.Parent);
	SetObjectOrEmpty(Out, TEXT("policy"), Record.Policy);
	Out->SetBoolField(TEXT("runnable"), bRunnable);
	Out->SetStringField(TEXT("scope"), TEXT("capability"));
	Out->SetBoolField(TEXT("success"), true);
	Out->SetStringField(TEXT("summary"), Record.Summary);
	Out->SetArrayField(TEXT("whenNotToUse"), McpHandlerUtils::ToJsonStringArray(Record.WhenNotToUse));
	Out->SetArrayField(TEXT("whenToUse"), McpHandlerUtils::ToJsonStringArray(Record.WhenToUse));
	return Out;
}
}

TSharedPtr<FJsonObject> McpGatewayDescribeCapability(
	const FMcpDiscoveryQuery& Input, const FMcpCapabilityStore& Store,
	FMcpToolEnabledPredicate IsToolEnabled)
{
	if (!Store.IsReady()) return McpGatewayCatalogUnavailable(TEXT("describe"), Store);

	const FString& Revision = Store.GetCatalogRevision();
	if (Input.Tool.IsEmpty()) return McpGatewayDescribeBrowse(Input, Store, IsToolEnabled);
	const TArray<FString> Parents = Store.GetParents();
	if (!Parents.ContainsByPredicate([&](const FString& P) { return P.Equals(Input.Tool, ESearchCase::CaseSensitive); }))
	{
		TSharedPtr<FJsonObject> Error = GatewayError(TEXT("describe"), TEXT("UNKNOWN_TOOL"),
			TEXT("Unknown tool. Call search to retrieve canonical tool names."));
		const TArray<FString> Suggestions = GatewayClosestMatches(Input.Tool, Parents, 3);
		Error->SetArrayField(TEXT("suggestions"), McpHandlerUtils::ToJsonStringArray(Suggestions));
		Error->SetObjectField(TEXT("nextCall"), Suggestions.Num() > 0
			? GatewayBuildNextCall(TEXT("describe"), Suggestions[0], FString(), FString())
			: GatewayBuildNextCall(TEXT("search"), FString(), FString(), FString()));
		return Error;
	}

	const TArray<const FMcpCapabilityRecord*> Siblings = Store.GetRecordsForParent(Input.Tool);
	// PUBLIC action names, not internal DispatchAction: all 50 manage_audio
	// capabilities share one DispatchAction, so this listed 1 action for 50.
	const TArray<FString> Actions = McpDistinctSorted(
		Siblings, [](const FMcpCapabilityRecord& R) -> FString { return McpCapabilityPublicAction(R); });

	if (!Input.bHasAction)
	{
		return McpGatewayToolSummary(Input.Tool, Actions, Input, IsToolEnabled(Input.Tool));
	}

	const FMcpCapabilityRecord* Record = Store.FindByParentAction(Input.Tool, Input.Action);
	if (!Record)
	{
		FMcpUnknownActionGuide Guide = GatewayGuideUnknownAction(
			Input.Tool, Input.Action, Actions, Store.GetParentsWithAction(Input.Action));
		McpSearchSupport::SuggestBySearch(Guide);
		TSharedPtr<FJsonObject> Error = GatewayError(TEXT("describe"), TEXT("UNKNOWN_ACTION"),
			FString::Printf(TEXT("Unknown action '%s' for %s.%s"), *Input.Action, *Input.Tool, *Guide.Hint));
		Error->SetArrayField(TEXT("availableActions"), McpHandlerUtils::ToJsonStringArray(Actions));
		Error->SetObjectField(TEXT("nextCall"), Guide.NextCall);
		Error->SetArrayField(TEXT("suggestions"), McpHandlerUtils::ToJsonStringArray(Guide.Suggestions));
		Error->SetStringField(TEXT("tool"), Input.Tool);
		return Error;
	}

	const TArray<FString> Names = ParameterNames(Record->InputSchema);
	if (Input.bHasParam && Input.Param.Contains(TEXT(",")))
	{
		return McpDescribeSeveralParameters(Input, Store, IsToolEnabled);
	}
	if (Input.bHasParam)
	{
		const FString Param = McpDeclaredName(*Record, Input.Param); // query for searchText, as execute takes it
		if (!Names.ContainsByPredicate([&](const FString& N) { return N.Equals(Param, ESearchCase::CaseSensitive); }))
		{
			TSharedPtr<FJsonObject> Error = GatewayError(TEXT("describe"), TEXT("UNKNOWN_PARAM"),
				FString::Printf(TEXT("Unknown parameter '%s' for capability '%s'."), *Input.Param, *Record->Id));
			const TArray<FString> Suggestions = GatewayClosestMatches(Input.Param, Names, 3);
			Error->SetArrayField(TEXT("availableParameters"), McpHandlerUtils::ToJsonStringArray(Names));
			Error->SetStringField(TEXT("capability"), Record->Id);
			const TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("describe"), FString(), FString(),
				Suggestions.Num() > 0 ? Suggestions[0] : FString());
			Next->SetStringField(TEXT("capability"), Record->Id);
			Error->SetObjectField(TEXT("nextCall"), Next);
			Error->SetArrayField(TEXT("suggestions"), McpHandlerUtils::ToJsonStringArray(Suggestions));
			if (Suggestions.Num() > 0 && GatewaySharedWords(Input.Param, Suggestions[0]) > 0) // as good as asked for: its contract comes along
			{
				const TSharedRef<FJsonObject> Near = MakeShared<FJsonObject>();
				Near->SetStringField(TEXT("param"), Suggestions[0]);
				Near->SetObjectField(TEXT("schema"), ParameterSchema(Record->InputSchema, Suggestions[0]));
				Error->SetObjectField(TEXT("nearest"), Near);
			}
			return Error;
		}
		auto Out = MakeShared<FJsonObject>();
		Out->SetStringField(TEXT("action"), McpCapabilityPublicAction(*Record));
		Out->SetStringField(TEXT("capability"), Record->Id);
		Out->SetStringField(TEXT("catalogRevision"), Revision);
		// Same capability, same consent requirement. Omitting the grant here made
		// the compact per-parameter describe useless for any consented write: the
		// caller still had to pay for a full-size describe just to mint a nonce.
		if (const TSharedPtr<FJsonObject> Grant = McpDescribeConsentGrant(*Record, Param)) Out->SetObjectField(TEXT("consentGrant"), Grant);
		Out->SetStringField(TEXT("message"), TEXT("Single parameter schema for this capability. Pass it with the exact casing shown."));
		Out->SetStringField(TEXT("operation"), TEXT("describe"));
		Out->SetStringField(TEXT("param"), Param);
		Out->SetStringField(TEXT("parentTool"), Record->Parent);
		Out->SetBoolField(TEXT("required"), IsRequired(Record->InputSchema, Param));
		Out->SetObjectField(TEXT("schema"), ParameterSchema(Record->InputSchema, Param));
		Out->SetStringField(TEXT("scope"), TEXT("parameter"));
		Out->SetBoolField(TEXT("success"), true);
		SetVariants(Out, *Record, Param);
		SetMigratedFrom(Out, Input, *Record);
		return Out;
	}

	if (Input.bHasGrammar) return McpDescribeGrammar(*Record, Input.Grammar, Revision);

	TSharedPtr<FJsonObject> Contract = CapabilityContract(*Record, Input.Tool, Revision, IsToolEnabled(Record->Parent));
	SetMigratedFrom(Contract, Input, *Record);
	// A family described by one member's own action answers that member alone (Describe/McpNativeGatewayDescribeMember.h).
	const FString Member = McpDescribedMember(*Record, Input.Action);
	if (!Member.IsEmpty()) McpScopeContractToMember(Contract, *Record, Member);
	else if (Input.MaxBytes > 0 && !McpIndexLongFamily(Contract, *Record, Input.MaxBytes))
	{
		Contract = CapabilityContract(*Record, Input.Tool, Revision, IsToolEnabled(Record->Parent));
		SetMigratedFrom(Contract, Input, *Record);
	}
	return Contract;
}
