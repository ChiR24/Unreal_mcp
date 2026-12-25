#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// ACTOR_NOT_FOUND from any handler said only "Actor not found" ("Bug1" beside Bug_01..Bug_10), then handed over a find by the
// same name; the labels that find would answer with are in the refusal itself.
namespace McpActorNotFoundGuidance
{
/** Up to Max labels of the actors in the running game, else in the open level, whose label or object name comes nearest Name
 *  (McpAssetNotFoundGuidance::NearNames); only of actors the active caller may reach. Game thread. */
TArray<FString> Near(const FString& Name, int32 Max = 5);
/** On a Receipt refused ACTOR_NOT_FOUND for the actorName in Arguments, or OBJECT_NOT_FOUND for that or a bare name sent as
 *  an object's: a suggestion with the nearest labels; of a name several actors share, the names that reach each. Game thread. */
void Add(const TSharedPtr<FJsonObject>& Receipt, const TSharedPtr<FJsonObject>& Arguments);
} // namespace McpActorNotFoundGuidance
