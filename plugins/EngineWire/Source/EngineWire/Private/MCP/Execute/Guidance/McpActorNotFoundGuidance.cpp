#include "MCP/Execute/Guidance/McpActorNotFoundGuidance.h"

#include "Dom/JsonValue.h"

namespace
{
// The actors of the running game that go by their role (McpHandlerUtils::ResolveRuntimeRole).
bool IsRole(const FString& Name)
{
	for (const TCHAR* Role : {TEXT("PlayerPawn"), TEXT("PlayerController"), TEXT("GameMode"), TEXT("GameState"), TEXT("PlayerState"), TEXT("HUD")})
	{
		if (Name.Equals(Role, ESearchCase::IgnoreCase)) return true;
	}
	return false;
}
} // namespace

namespace McpActorNotFoundGuidance
{
void Add(const TSharedPtr<FJsonObject>& Receipt, const TSharedPtr<FJsonObject>& Arguments)
{
	FString Code, Name;
	if (!Receipt.IsValid() || !Arguments.IsValid() || !Receipt->TryGetStringField(TEXT("errorCode"), Code) ||
		Code != TEXT("ACTOR_NOT_FOUND") || !Arguments->TryGetStringField(TEXT("actorName"), Name) || Name.IsEmpty())
	{
		return;
	}
	// No label to search for: the player of a running game had no pawn just then, and the search this pointed at found nothing.
	if (IsRole(Name))
	{
		Receipt->SetArrayField(TEXT("suggestions"), {MakeShared<FJsonValueString>(FString::Printf(
			TEXT("'%s' is a role in the running game, and nothing holds it now: either no Play is running (control_editor play), or the ")
			TEXT("game has none at this moment (after a death, between two levels, in a cutscene). Send the call again once it has one."), *Name))});
		return;
	}
	TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("findBy"), TEXT("name"));
	Params->SetStringField(TEXT("name"), Name);
	TSharedPtr<FJsonObject> Next = MakeShared<FJsonObject>();
	Next->SetStringField(TEXT("operation"), TEXT("execute"));
	Next->SetStringField(TEXT("tool"), TEXT("control_actor"));
	Next->SetStringField(TEXT("action"), TEXT("find"));
	Next->SetObjectField(TEXT("params"), Params);
	Receipt->SetArrayField(TEXT("suggestions"), {MakeShared<FJsonValueString>(FString::Printf(
		TEXT("No actor in the world is labeled or named '%s'; control_actor find by name lists near labels under similar."), *Name))});
	Receipt->SetObjectField(TEXT("nextCall"), Next);
}
} // namespace McpActorNotFoundGuidance
