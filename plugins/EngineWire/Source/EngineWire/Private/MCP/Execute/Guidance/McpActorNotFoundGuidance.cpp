#include "MCP/Execute/Guidance/McpActorNotFoundGuidance.h"

#include "Dom/JsonValue.h"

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
