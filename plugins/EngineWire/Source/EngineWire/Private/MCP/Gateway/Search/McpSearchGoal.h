#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"

// search's goal (Search/McpSearchGoal.cpp): the whole task in the caller's words, beside the few words of query.
// A model searches a step of its task ("list actors level" to line crates up) and never learns that one capability
// does the whole job; ranking the goal as well names those capabilities on the same reply, under forGoal.

/** The most rows forGoal lists. */
constexpr int32 McpSearchGoalRows = 3;
/** A goal past this many characters is cut before it is ranked. */
constexpr int32 McpSearchMaxGoalChars = 500;

/**
 * Result with forGoal added: the first rows the same search ranks for Input.Goal (same filters, first page), less
 * those the query's own first rows already show, each as {capability, summary, nextCall}. Result unchanged when there
 * is no goal, the search failed or reads a later page.
 */
TSharedPtr<FJsonObject> McpSearchWithGoal(const TSharedPtr<FJsonObject>& Result, const FMcpDiscoveryQuery& Input,
	const FMcpCapabilityStore& Store, FMcpToolEnabledPredicate IsToolEnabled);
