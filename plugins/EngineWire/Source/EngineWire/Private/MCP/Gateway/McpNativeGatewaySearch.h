// McpNativeGatewaySearch.h — deterministic capability search for the unreal gateway
//
// The match rules (McpNativeGatewaySearchMatch.h) and field-weighted BM25 (Search/McpSearchBm25.h) find the records a
// request can mean, and the reranker (Search/McpSearchRerank.h) orders them with a total order. Within one ranking mode
// the same query gives the same rows in the same order; the mode is the reply's ranking field, lexical while the dense
// encoder warms after the server starts (or when it failed to load) and hybrid once it is ready, and the two can order
// the same query differently.
//
// Reads only the generated capability store. There is no alternate catalog: an
// unavailable store yields a typed error, never substituted metadata.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpCapabilityStore;

/** Runtime capability probe: is this parent tool currently exposed to the session? */
using FMcpToolEnabledPredicate = TFunctionRef<bool(const FString&)>;

/** Search default/maximum budgets, shared with the gateway tool schema. */
constexpr int32 McpSearchDefaultLimit = 12;
constexpr int32 McpSearchMaxLimit = 25;

struct FMcpDiscoveryQuery
{
	FString Query;
	/** search: the whole task in the caller's words, ranked as well into forGoal (Search/McpSearchGoal.h). */
	FString Goal;
	FString Domain;
	FString Family;
	FString Tool;
	FString Action;
	FString Capability;
	FString Param;
	FString Effect;
	/** One of the 12 intent families (Search/McpSearchIntentFamilies.h): search filters by it, describe lists it. */
	FString Intent;
	bool bHasIntent = false;
	/** describe: "gbnf" or "json-schema", the decoding grammar of the capability's execute call (Grammar/McpGatewayGrammar.h). */
	FString Grammar;
	bool bHasGrammar = false;
	bool bHasDomain = false; // search filters by it; describe browses it
	bool bHasFamily = false;
	bool bHasTool = false;
	bool bHasEffect = false;
	bool bHasAction = false;
	bool bHasCapability = false; // search only: describe resolves the id to its tool and action first
	bool bHasParam = false;
	bool bHasLimit = false; // describe pages a listing at Limit only when the caller sent one
	FString Cursor; // search: a nextCursor sent back, which supersedes Offset
	bool bHasCursor = false;
	int32 Limit = McpSearchDefaultLimit;
	int32 Offset = 0;
	int32 MaxBytes = 0; // 0 -> McpMaxResultBytes; the schema accepted maxBytes but native ignored it
	/** search: the caller may read project data (Read scope or Admin), so saved recipes are listed as list_recipes would. */
	bool bMayReadProject = false;
	/** search: each sent integer that was clamped, {parameter, requested, applied, reason}. */
	TArray<TSharedPtr<FJsonValue>> Coercions;
};

/**
 * Per-matched-word score bonus for multi-word queries. Ranks a record that
 * covers more of the query above one that covers less, so a natural phrase
 * ("create new level map") surfaces the capability matching the most words
 * rather than returning nothing at all.
 */
constexpr int32 McpSearchWordCoverageBonus = 5;
/**
 * When the query names every word of a record's OWN action (two words or more)
 * and the record matches every query word: "delete blueprint graph node" is
 * delete_node, where a folded record's aliases used to out-score it word by word.
 */
constexpr int32 McpSearchActionCoveredBonus = 50;
/**
 * When every word of a multi-word query is named by the record's action, aliases,
 * family, domain or topics (not its summary): "change button text" is all of
 * set_widget_layout's vocabulary, while add_content_widget matched two of its words
 * through alias names at 50 each and outranked it.
 */
constexpr int32 McpSearchFullCoverageBonus = 100;
/**
 * When a topic holds a multi-word query as written: the record's author named that very request,
 * which beats the same words matched one by one elsewhere. "tag an asset" went to query_asset (its
 * find_by_tag and query_asset names) over set_metadata's own topic, "connect blueprint nodes" to
 * edit_level_blueprint over edit_graph's.
 */
constexpr int32 McpSearchPhraseTopicBonus = 50;
/**
 * A word the actions (ids and aliases) of this many parent tools hold is generic: create, set, get, add, actor, mesh,
 * component. It names no action by itself, so in a request that opens with an action verb an alias scores such a word
 * only when the request also holds a word that sets the alias apart: "create actor with mesh component" does not ask
 * for create_spline_mesh_component (McpSearchActionWords).
 */
constexpr int32 McpSearchGenericWordTools = 10;
/**
 * When the query opens with a read word ("get actor location", "what is in this
 * folder"), a matching record whose effect is read ranks ahead: set_transform used
 * to answer "get actor location". Only reorders records that already matched.
 */
constexpr int32 McpSearchReadIntentBonus = 40;
/** The same for a query that opens with a delete word and a record whose effect is destructive. */
constexpr int32 McpSearchDeleteIntentBonus = 40;
/**
 * A first hit whose runner-up scores at most this percentage of it, and that needs no consent, carries its signature
 * and execute call so a caller can skip describe. Scores are reranker probabilities (Search/McpSearchRerank.h), so
 * this is the runner-up's probability against the first's; held to 95% precision by tests/eval/confident-hit.test.ts on the
 * lexical ranking.
 */
constexpr int32 McpSearchConfidentRatioPercent = 30;
/**
 * The same ratio once the dense half and the cross-encoder rank too (hybrid). Their fused probabilities sit closer
 * together for a right first hit and a wrong one, so the lexical 30% let 883 per 1,000 confident rows be right on
 * requests nothing was fitted on. Chosen on the training requests (8,875, written by another model than the probes):
 * the largest ratio whose confident rows are right at least 95% of the time there, 3% (952 per 1,000, nearly a third
 * of them confident). Held on the held-out requests by EngineWire.Gateway.SearchHeldOut.
 */
constexpr int32 McpSearchHybridConfidentRatioPercent = 3;
// A first page stops at the first row scoring under this share of the top one (after 3 rows); the rest pages on. As a
// probability ratio, 1% keeps the rows a request can still mean and drops the long tail (tests/eval/wording-probe.test.ts).
constexpr int32 McpSearchKeepRatioPercent = 1;
/** A describe page's ceiling, and a browse level's page when no limit is sent (MAX_DESCRIBE_LIMIT, DEFAULT_BROWSE_LIMIT). */
constexpr int32 McpDescribeMaxLimit = 50;
// Search result byte budget (24 KB); a page that would pass it is cut short and
// reported as truncated by "byte-budget".
constexpr int32 McpMaxResultBytes = 24576;

/** Typed error emitted when the generated capability catalog failed to load. */
TSharedPtr<FJsonObject> McpGatewayCatalogUnavailable(
	const FString& Operation, const FMcpCapabilityStore& Store);

/** Bounded, ranked, capability-level search over the generated catalog. */
TSharedPtr<FJsonObject> McpGatewaySearchCapabilities(
	const FMcpDiscoveryQuery& Query, const FMcpCapabilityStore& Store,
	FMcpToolEnabledPredicate IsToolEnabled);

/** Prepares search on a background thread, at the server's start: the encoder (Search/Dense/McpDenseSearch.h), then one
 *  search, which builds what the first one asked would otherwise wait seconds for (the word index, the typo vocabulary). */
void McpWarmSearch();
