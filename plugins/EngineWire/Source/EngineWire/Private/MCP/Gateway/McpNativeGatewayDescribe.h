// McpNativeGatewayDescribe.h — capability describe for the unreal gateway.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"

class FMcpCapabilityStore;
struct FMcpCapabilityRecord;

/** The consent grant describe hands over for Record (Describe/McpNativeGatewayDescribeConsent.cpp): at the level Param raises it
 *  to when given; null when a call needs none. Each mints a fresh single-use nonce. */
TSharedPtr<FJsonObject> McpDescribeConsentGrant(const FMcpCapabilityRecord& Record, const FString& Param = FString());
/** The 12 intent families with what each covers, how many capabilities it holds and the describe that lists them. */
TArray<TSharedPtr<FJsonValue>> McpDescribeIntentRows(const FMcpCapabilityStore& Store);
/** describe { intent }: one intent family's capabilities, by domain and then id, paged as a family listing is. */
TSharedPtr<FJsonObject> McpDescribeIntent(const FMcpCapabilityStore& Store, const FString& Intent, int32 Offset, int32 Limit,
	FMcpToolEnabledPredicate IsToolEnabled);
/** describe { capability, grammar }: the GBNF or JSON Schema of Record's execute call (Grammar/McpGatewayGrammar.h). */
TSharedPtr<FJsonObject> McpDescribeGrammar(const FMcpCapabilityRecord& Record, const FString& Grammar, const FString& Revision);

/** Progressive discovery: catalog -> domain -> family -> one capability -> one parameter. */
/** describe without a tool: the domains, one domain's families, or one family's capabilities. */
TSharedPtr<FJsonObject> McpGatewayDescribeBrowse(
	const FMcpDiscoveryQuery& Input, const FMcpCapabilityStore& Store, FMcpToolEnabledPredicate IsToolEnabled);
/** describe { tool }: the parent's action names and a browse call, the whole list unless the caller sent limit. */
TSharedPtr<FJsonObject> McpGatewayToolSummary(
	const FString& Tool, const TArray<FString>& Actions, const FMcpDiscoveryQuery& Input, bool bEnabled);
/** describe { capability, param "a, b" }: each named parameter as a describe of it alone answers, in one reply (Describe/McpNativeGatewayDescribeSeveral.cpp). */
TSharedPtr<FJsonObject> McpDescribeSeveralParameters(const FMcpDiscoveryQuery& Input, const FMcpCapabilityStore& Store,
	FMcpToolEnabledPredicate IsToolEnabled);
/** Copy of a capability input schema without the `action` envelope key. */
TSharedPtr<FJsonObject> McpStripActionFromInputSchema(const TSharedPtr<FJsonObject>& Schema);
TSharedPtr<FJsonObject> McpGatewayDescribeCapability(
	const FMcpDiscoveryQuery& Input, const FMcpCapabilityStore& Store,
	FMcpToolEnabledPredicate IsToolEnabled);
