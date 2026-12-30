// McpNativeGatewayCatalog.h — what a capability record shows a caller: its availability, its search row, and the
// availability gate execute applies (engine version, editor state).

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

class FMcpToolRegistry;
class FMcpDynamicToolManager;
class FMcpToolDefinition;
struct FMcpCapabilityRecord;
struct FMcpDiscoveryQuery;

/** The first feature availability.compiled names that this build did not compile (McpCompiledFeatures), else empty. */
FString McpMissingCompiledFeature(const FMcpCapabilityRecord& Record);

/** The first engine role (or role domain) availability.roles names that nothing plays on this engine at the last
 *  refresh (McpEngineRoles), else empty; OutWhy says what was searched. Any thread. */
FString McpMissingEngineRole(const FMcpCapabilityRecord& Record, FString* OutWhy = nullptr);

/** Whether this editor has the capability: every switch it names is on (McpCapabilitySwitches.h), this build compiled
 *  every feature it lists, every role it lists resolves and no optional pack route is a fallback only. */
bool McpRunsOnThisEngine(const FMcpCapabilityRecord& Record);

/**
 * availability as search and describe report it: status (available, disabled when the parent tool is off,
 * switched_off when an opt-in integration it belongs to is off, unavailable when this build left out a feature the
 * record needs, a pack has only a fallback (missing_adapter with missingAdapter), or nothing here plays one of
 * its engine roles) and the reasons (switched_off with switchedOff and
 * howToTurnOn; not_compiled with missingFeature; engine_role with missingRole and missingRoleWhy), then the record's
 * declared plugins, editor states, compiled features, roles and switches.
 */
TSharedPtr<FJsonObject> McpCapabilityAvailabilityView(const FMcpCapabilityRecord& Record, bool bEnabled);

/**
 * One search row. Its nextCall describes the capability, or enables a disabled tool through configure first;
 * runnable is false for a disabled parent or an unavailable build feature, engine role or integration.
 */
TSharedPtr<FJsonObject> McpSearchRow(const FMcpCapabilityRecord& Record, bool bEnabled);

/** A record's summary to its first sentence, as a search row shows it (a row with a signature keeps it whole). With Most, a
 *  text to as many whole sentences as that many characters hold, one at the least. */
FString McpOneLineSummary(const FString& Summary, int32 Most = 0);

/** The message and nextCall of a search that matched nothing. */
void McpSearchEmptyAdvice(FJsonObject& Out, const FString& Query);

/** The filters a search applied, as sent. */
TSharedPtr<FJsonObject> McpSearchFilters(const FMcpDiscoveryQuery& Input);

// What McpCheckBuildGate and then McpCheckEditorStateGate refuse (OutCode and OutMessage set); true when the call may
// proceed. Lives here so the execute validation file stays under the pure-line ceiling.
bool McpCheckAvailabilityGate(const FMcpCapabilityRecord& Record, FString& OutCode, FString& OutMessage);

// Refuses a capability whose opt-in integration is off (SWITCHED_OFF, with how to turn it on), or one whose feature
// this build left out or one of whose engine roles nothing plays here (FEATURE_UNAVAILABLE, naming it).
bool McpCheckBuildGate(const FMcpCapabilityRecord& Record, FString& OutCode, FString& OutMessage);

// The part of that gate that depends on what the editor is doing now: refuses one that is not a read while a Live
// Coding compile runs (LIVE_CODING_ACTIVE: the engine marks nothing unsaved then), a change while Play runs whose
// editorStates leave Play out, and one whose editorStates exclude "edit" while no Play world runs (both
// EDITOR_STATE_MISMATCH). Refused because of Play, the message says whose Play it is (McpPlaySession::WhosePlay): Caller
// is the call's owner (McpCapabilityPrincipal::CallOwner) and Client its session, so a caller's own Play reads as its own.
bool McpCheckEditorStateGate(const FMcpCapabilityRecord& Record, FString& OutCode, FString& OutMessage,
	const FString& Caller = FString(), const FString& Client = FString());

// Whether a call is about the Play that runs now, so it cannot wait for its end (options.afterPlay): one that needs a
// running game, or one of control_editor play's own actions but the start, stop above all.
bool McpIsAboutThisPlay(const FMcpCapabilityRecord& Record, const FString& DispatchTarget);

// Discovery (search/describe) is sourced from the generated capability store;
// see McpNativeGatewaySearch.h and McpNativeGatewayDescribe.h.
