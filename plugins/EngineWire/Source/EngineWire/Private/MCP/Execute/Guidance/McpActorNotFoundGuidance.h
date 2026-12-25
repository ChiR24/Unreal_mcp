#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// ACTOR_NOT_FOUND from any handler said only "Actor not found" ("Bug1" beside Bug_01..Bug_10). A find by the same name
// answers with the labels it resembles (similar), so the refusal hands that call over.
namespace McpActorNotFoundGuidance
{
/** On a Receipt refused ACTOR_NOT_FOUND for the actorName in Arguments: a suggestion saying so, and that find as its
 *  nextCall; of a name several actors share, the names that reach each. Game thread. */
void Add(const TSharedPtr<FJsonObject>& Receipt, const TSharedPtr<FJsonObject>& Arguments);
} // namespace McpActorNotFoundGuidance
