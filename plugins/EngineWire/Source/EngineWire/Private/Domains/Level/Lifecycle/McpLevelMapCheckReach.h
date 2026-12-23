#pragma once

#include "CoreMinimal.h"

class AActor;
class FTokenizedMessage;
class UWorld;

/**
 * Map Check as a caller held to paths is told it. The engine checks the whole open world, so beside each message on
 * another team's actor, some messages on the caller's own actors come from another team's content: their actor standing
 * in the same place (named), their light sharing a light GUID (named), their sky light or sky atmosphere making one more,
 * and notes on the whole world that count every level's content. Those are not told, and the ones about the caller's own
 * content are worked out again among its own actors and levels, as the check gives them where they are the only ones.
 */
namespace McpMapCheckReach
{
// Whether the running request's caller is told of Message as the engine gave it (every caller not held to paths is).
bool Told(const FTokenizedMessage& Message);

// For a caller held to paths, the messages of the kinds Told leaves out, for each of Actors (the actors the check ran on,
// the caller's own), as the check gives them where the caller's content is the world's only content. With WholeMap,
// the map check's own checks of that world too (light GUIDs, level file names). Listed is what the log's listing gives of
// that check: it holds each of these messages too, unless its severity filters hide them, so none of a severity it holds
// none of is given.
TArray<TSharedRef<FTokenizedMessage>> OwnWorldWide(const TArray<AActor*>& Actors, UWorld* WholeMap,
                                                   TConstArrayView<TSharedRef<FTokenizedMessage>> Listed);
} // namespace McpMapCheckReach
