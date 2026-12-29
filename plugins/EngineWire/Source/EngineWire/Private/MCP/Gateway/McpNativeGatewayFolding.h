// McpNativeGatewayFolding.h — folded capability families on the native door
//
// A folded record stands for a set of bridge actions that differ only by one
// selector value. These data fields on the record drive the fold at execute
// time and nothing else does:
//   routing.dispatchBy    selector value -> bridge action, for a call that names
//                         the primary operation;
//   legacyIds[n].folded   the selector values an old name implied, for a call
//                         that still names the old action (or its alias id);
//   legacyIds[n].aliases  the aliases that old action declared, which name
//                         its pair as the old action does.
// The two steps run in this order: the pins are injected
// before schema validation, the action is chosen after it.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpCapabilityRecord;
struct FMcpLegacyPair;

/** Parse legacyIds[] and routing.dispatchBy into the record. False with OutError on a malformed fold. */
bool McpParseRecordFolding(
	const TSharedPtr<FJsonObject>& Record, FMcpCapabilityRecord& Out, FString& OutError);

/** The record's pair named Action, primary or folded; null when it declares none. */
const FMcpLegacyPair* McpFindLegacyPair(const FMcpCapabilityRecord& Record, const FString& Action);

/**
 * The action the caller actually named: the pair carrying the alias the call
 * used (in `capability`, or as `tool`.`action`) unless `action` names a pair
 * itself, else `action` of the generated form, or the action segment of a
 * `capability` that resolved through an alias. Empty when the caller named the
 * record by its own id.
 */
FString McpRequestedLegacyAction(const TSharedPtr<FJsonObject>& GatewayParams, const FMcpCapabilityRecord& Record);

/**
 * Inject the pins a folded old name implies, never overriding what the caller
 * sent. Returns false when the caller supplied the pinned selector with a
 * disagreeing value: a legacy caller never sent the selector pre-fold, so a
 * conflict is a contradictory request that must be refused, not dispatched.
 * OutConflictKey / OutPinnedValue name the selector and the value it pins.
 */
bool McpApplyFoldedPins(
	const FMcpCapabilityRecord& Record, const FString& RequestedAction,
	const TSharedPtr<FJsonObject>& Params, FString* OutConflictKey = nullptr,
	FString* OutPinnedValue = nullptr);

/** Name as Record declares it: itself, or the one declared name it is a neighbour of and can mean (widgetName: widget),
 *  of those the variant reads when one is asked for; itself again when there is none. */
FString McpDeclaredName(const FMcpCapabilityRecord& Record, const FString& Name, const FString& Variant = FString());

/** A step of a batch runs on the handler of its own Action, past the checks of a direct call, and what that did not read was
 *  dropped behind a success. A field under a neighbour of its name is taken as a direct call takes it (collection for
 *  collectionPath); what is left that Action of Parent does not read comes back as a sentence, empty when there is none. Own:
 *  the fields of the batch itself. */
FString McpTakeStepFields(const FString& Parent, const FString& Action, const TSharedPtr<FJsonObject>& Step, const TSet<FString>& Own);

/**
 * Take a parameter sent under a neighbour of its name (widgetName for widget)
 * and a listing's limit over its page as a full page,
 * then fill in an omitted selector when the sent parameters that the variants
 * do not all share are declared by exactly one variant; otherwise leave the
 * params alone so the default variant runs as before.
 */
void McpInferParams(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Params);

/** The choice a family's selector has for Word, the old action of one of its members (find_functions: functions); empty for any other word. */
FString McpChoiceOfAction(const FMcpCapabilityRecord& Record, const FString& Word);

// What a call that sends Word as Name, among the names Given, is taken to mean by McpInferParams, for who reads a call before it is made.
FString McpNameTaken(const FMcpCapabilityRecord& Record, const FString& Name, const FString& Word, const TSet<FString>& Given, const FString& Variant);

/** The selector values whose variants declare every sent parameter the variants do not all share; empty when the
 *  params name none of those. Two or more mean the params fit several variants: the refusal names them. */
TArray<FString> McpFoldSelectorCandidates(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Params);

/** For an execute that named a tool and no action: the one action of that tool whose inputs declare every parameter
 *  sent, "" when none or several do. A small model sent manage_blueprint with the function finder's params only. */
FString McpToolActionFitting(const FString& Tool, const TSharedPtr<FJsonObject>& Sent);

/** The one capability, under Parent or under any tool when Parent is empty, whose inputs declare every parameter sent;
 *  null when none or several do. An execute naming neither a tool nor a capability sent its params only. */
const FMcpCapabilityRecord* McpRecordFitting(const FString& Parent, const TSharedPtr<FJsonObject>& Sent);

/**
 * The bridge action to dispatch once params are validated: an old name
 * dispatches itself, the primary maps its selector through dispatchBy, and
 * anything else is the primary action passed in. An unmapped selector value
 * returns EMPTY (fail closed) — validation enforces the selector's enum,
 * which the map keys equal, so this only guards a malformed record from
 * silently dispatching the primary.
 */
FString McpResolveDispatchAction(
	const FMcpCapabilityRecord& Record, const FString& RequestedAction,
	const TSharedPtr<FJsonObject>& Params, const FString& PrimaryAction);

/**
 * A consent grant naming a FOLDED {tool}.{action} pair authorizes that pair's
 * operation specifically. Returns false (with OutGrantedPairName set) when
 * such a grant is used to dispatch a different action of the same family; a
 * grant naming the canonical id, an alias, or a non-folded name authorizes
 * the whole family and always passes.
 */
bool McpFoldedGrantMatchesDispatch(
	const FMcpCapabilityRecord& Record, const FString& GrantedCapability,
	const FString& DispatchTarget, FString& OutGrantedPairName);
