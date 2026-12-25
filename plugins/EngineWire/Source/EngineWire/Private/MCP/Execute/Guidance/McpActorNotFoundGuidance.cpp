#include "MCP/Execute/Guidance/McpActorNotFoundGuidance.h"

#include "Dom/JsonValue.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"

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

// The names that reach the actors that share Name, which a lookup answers with none of them; the first few are enough.
TArray<FString> Sharing(const FString& Name)
{
	TArray<FString> Out;
	UWorld* World = McpHandlerUtils::GetPlayOrEditorWorld();
	if (!World) return Out;
	const EActorIteratorFlags Flags = World->WorldType == EWorldType::Editor ? EActorIteratorFlags::SkipPendingKill
		: EActorIteratorFlags::OnlyActiveLevels | EActorIteratorFlags::SkipPendingKill;
	for (TActorIterator<AActor> It(World, AActor::StaticClass(), Flags); It && Out.Num() < 6; ++It)
	{
		if ((It->GetActorLabel().Equals(Name, ESearchCase::IgnoreCase) || It->GetName().Equals(Name, ESearchCase::IgnoreCase)) &&
			McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
		{
			Out.Add(McpActorRef(*It));
		}
	}
	return Out;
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
	if (const TArray<FString> Shared = Sharing(Name); Shared.Num() > 1)
	{
		Receipt->SetArrayField(TEXT("suggestions"), {MakeShared<FJsonValueString>(FString::Printf(
			TEXT("'%s' names more than one actor, so none was taken: send the one meant by its own name (%s%s)."), *Name,
			*FString::Join(Shared, TEXT(", ")), Shared.Num() == 6 ? TEXT(", ...") : TEXT("")))});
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
