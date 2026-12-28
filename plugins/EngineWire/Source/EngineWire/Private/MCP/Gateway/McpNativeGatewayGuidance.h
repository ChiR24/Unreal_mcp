// McpNativeGatewayGuidance.h — gateway error envelopes and closest-match guidance
//
// Depends on nothing but CoreMinimal, JSON and the capability record, so guided
// self-correction is shared by discovery and execute without dragging in the tool registry.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

struct FMcpCapabilityRecord;

/** Build a gateway error envelope (success=false) reused by search/describe/execute. */
inline TSharedPtr<FJsonObject> GatewayError(const FString& Operation, const FString& ErrorCode, const FString& Message)
{
	auto Obj = MakeShared<FJsonObject>();
	Obj->SetBoolField(TEXT("success"), false);
	Obj->SetStringField(TEXT("operation"), Operation);
	Obj->SetStringField(TEXT("errorCode"), ErrorCode);
	Obj->SetStringField(TEXT("error"), Message);
	Obj->SetStringField(TEXT("message"), Message);
	return Obj;
}

/** Edit-distance for closest-match suggestions. */
int32 GatewayLevenshtein(const FString& A, const FString& B);

/** Ranked closest candidates to Target by words in common, letters with a substring boost, shared prefix, then name. */
TArray<FString> GatewayClosestMatches(const FString& Target, const TArray<FString>& Candidates, int32 Limit = 3);
/** How many words of three letters or more two names have in common. */
int32 GatewaySharedWords(const FString& A, const FString& B);

/** Build a directly-invokable gateway request payload (omitted parts stay absent). */
TSharedPtr<FJsonObject> GatewayBuildNextCall(const FString& Operation, const FString& Tool, const FString& Action, const FString& Param);

/** What an UNKNOWN_ACTION hands back: suggestions, the call to make next, and a message hint. */
struct FMcpUnknownActionGuide
{
	TArray<FString> Suggestions;
	TSharedPtr<FJsonObject> NextCall;
	/** " 'x' is a <tool> action." when another tool owns the name, else empty. */
	FString Hint;
	/** The space an unknown capability was named in (inspect, blueprint): what a search finds there is suggested first. */
	FString Space;
};

/**
 * Guidance for an action a tool does not have. The one OTHER tool that owns the
 * exact name wins (manage_blueprint.set_blueprint_variables -> control_actor).
 * When no suggestion shares the action's verb, even with a one-letter typo,
 * the name is searched instead: save_asset used to be sent to move_asset,
 * while saving is control_editor.save_all. Otherwise the closest action of this
 * tool.
 */
FMcpUnknownActionGuide GatewayGuideUnknownAction(const FString& Tool, const FString& Action,
	const TArray<FString>& Actions, const TArray<FString>& OwningTools);

/**
 * Guidance for a capability id nothing carries, shared by describe and execute. A capability under another namespace
 * whose action is the same (control_actor.get_property -> inspect.get_property) is described next; else the closest id
 * when its action is a typo away, else a search for the action's words. Edit distance alone sent get_property to
 * control_actor.get_components.
 */
FMcpUnknownActionGuide GatewayGuideUnknownCapability(const FString& Capability, const TArray<FString>& Ids);

/**
 * The call that turns a disabled parent tool back on, its category included (enable_tools re-enables both): the
 * nextCall of a disabled capability.
 */
TSharedPtr<FJsonObject> GatewayEnableToolNextCall(const FString& ParentTool);

/** nextCall envelope pointing a disabled-capability caller at configure. */
TSharedPtr<FJsonObject> GatewayDisabledCapabilityGuidance(const FString& ParentTool);

/** nextCall envelope pointing a schema-refused caller at describe. */
TSharedPtr<FJsonObject> GatewaySchemaGuidance(
	const FString& ParentTool, const FString& Action, const FString& Pointer);

/** What Action reads of Record's declared parameters: of a family, those of the member it runs (the other members' names
 *  are no help to such a call); all of them where it runs no one member. */
TSharedPtr<FJsonObject> GatewayActionProperties(const FMcpCapabilityRecord& Record, const FString& Action);

/**
 * A params refusal: the schema guidance plus the declared parameter names (allowedParameters; of a family, those the
 * member Action runs reads), the ones closest to the field the pointer names (suggestions), and a describe of the
 * closest one, or of that member's contract. With Sent (the params as sent), a wrong value of a parameter that is there
 * names that parameter's describe alone, and a pointer at a second params object inside them has that call with its keys
 * moved up as the next call.
 */
TSharedPtr<FJsonObject> GatewaySchemaViolationGuidance(const FString& ParentTool, const FString& Action,
	const FString& Pointer, const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Sent = nullptr);
