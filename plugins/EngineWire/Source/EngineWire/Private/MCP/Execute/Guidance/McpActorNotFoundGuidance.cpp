#include "MCP/Execute/Guidance/McpActorNotFoundGuidance.h"

#include "Dom/JsonValue.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "MCP/Execute/Guidance/McpAssetNotFoundGuidance.h"

namespace
{
// The actors of the running game that go by their role (McpHandlerUtils::ResolveRuntimeRole).
bool IsRole(const FString& Name)
{
	for (const TCHAR* Role : {TEXT("GameInstance"), TEXT("PlayerPawn"), TEXT("PlayerController"), TEXT("GameMode"), TEXT("GameState"), TEXT("PlayerState"), TEXT("HUD")})
	{
		if (Name.Equals(Role, ESearchCase::IgnoreCase)) return true;
	}
	return false;
}

// The actors the active caller may reach.
TArray<AActor*> Reachable()
{
	TArray<AActor*> Out;
	UWorld* World = McpHandlerUtils::GetPlayOrEditorWorld();
	if (!World) return Out;
	const EActorIteratorFlags Flags = World->WorldType == EWorldType::Editor ? EActorIteratorFlags::SkipPendingKill
		: EActorIteratorFlags::OnlyActiveLevels | EActorIteratorFlags::SkipPendingKill;
	for (TActorIterator<AActor> It(World, AActor::StaticClass(), Flags); It; ++It)
	{
		if (McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) Out.Add(*It);
	}
	return Out;
}

// The actor a refused call named; empty when it named none.
FString Named(const FString& Code, const FJsonObject& Arguments)
{
	FString Name;
	const bool bObject = Code == TEXT("OBJECT_NOT_FOUND");
	if (!bObject && Code != TEXT("ACTOR_NOT_FOUND")) return Name;
	Arguments.TryGetStringField(TEXT("actorName"), Name);
	for (const TCHAR* Key : {TEXT("objectPath"), TEXT("name")})
	{
		if (bObject && Name.IsEmpty()) Arguments.TryGetStringField(Key, Name);
	}
	return Name.Contains(TEXT("/")) ? FString() : Name;
}
} // namespace

namespace McpActorNotFoundGuidance
{
TArray<FString> Near(const FString& Name, int32 Max)
{
	TArray<TPair<FString, FString>> Names;
	for (const AActor* Actor : Reachable())
	{
		Names.Emplace(Actor->GetActorLabel(), Actor->GetActorLabel());
		Names.Emplace(Actor->GetName(), Actor->GetActorLabel());
	}
	return McpAssetNotFoundGuidance::NearNames(Name, Names, Max);
}

void Add(const TSharedPtr<FJsonObject>& Receipt, const TSharedPtr<FJsonObject>& Arguments)
{
	FString Code, Id;
	if (!Receipt.IsValid() || !Arguments.IsValid() || !Receipt->TryGetStringField(TEXT("errorCode"), Code)) return;
	// Keep bind_groom's existing wire code. Only a missing actor (never a missing groom) has this code there.
	if (Code == TEXT("NOT_FOUND") && Receipt->TryGetStringField(TEXT("capabilityId"), Id) && Id == TEXT("animation_physics.bind_groom"))
	{
		Code = TEXT("ACTOR_NOT_FOUND");
	}
	const FString Name = Named(Code, *Arguments);
	if (Name.IsEmpty()) return;
	// No label to search for: the player of a running game had no pawn just then, and the search this pointed at found nothing.
	if (IsRole(Name))
	{
		Receipt->SetArrayField(TEXT("suggestions"), {MakeShared<FJsonValueString>(FString::Printf(
			TEXT("'%s' is a role in the running game, and nothing holds it now: either no Play is running (control_editor play), or the ")
			TEXT("game has none at this moment (after a death, between two levels, in a cutscene). Send the call again once it has one."), *Name))});
		return;
	}
	// The names that reach the actors that share Name, which a lookup answers with none of them; the first few are enough.
	TArray<FString> Shared;
	for (const AActor* Actor : Reachable())
	{
		if (Shared.Num() < 6 && (Actor->GetActorLabel().Equals(Name, ESearchCase::IgnoreCase) || Actor->GetName().Equals(Name, ESearchCase::IgnoreCase)))
		{
			Shared.Add(McpActorRef(Actor));
		}
	}
	if (Shared.Num() == 1) return; // it is there: something else was not found
	const TArray<FString> Labels = Shared.Num() == 0 ? Near(Name) : TArray<FString>();
	Receipt->SetArrayField(TEXT("suggestions"), {MakeShared<FJsonValueString>(
		Shared.Num() > 1 ? FString::Printf(TEXT("'%s' names more than one actor, so none was taken: send the one meant by its own name (%s%s)."), *Name,
			*FString::Join(Shared, TEXT(", ")), Shared.Num() == 6 ? TEXT(", ...") : TEXT(""))
		: Labels.Num() > 0 ? FString::Printf(TEXT("No actor in the world is labeled or named '%s'; the nearest labels: %s."), *Name, *FString::Join(Labels, TEXT(", ")))
		: FString::Printf(TEXT("No actor in the world is labeled or named '%s', nor near it (control_actor list names those there are; a widget goes by its name only while a running game shows it)."), *Name))});
}
} // namespace McpActorNotFoundGuidance
