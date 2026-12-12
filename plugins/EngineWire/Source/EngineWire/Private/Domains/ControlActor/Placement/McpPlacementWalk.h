// Copyright (c) 2025 EngineWire Contributors
// The walk check of a move of several actors (control_actor set_transform with actors or actorNames): whether a person
// walking in from around them can still walk up to each one. A nav mesh is built away from the level (McpNavProbe) for
// the level's own agent over the moved actors and 6 m round them, with every solid of the level there and the actors
// where they now stand; it is walked from the edge of that area, and an actor no reached floor lies beside is cut off.
// A layout that cuts pieces off is one a layout engine exists for: the reply names it (compile_interior furnishes a room
// with every piece walked to and proves it) at the moment the hand placement went wrong, so the tool a model already
// used tells it what it did and what does it right.
#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;

namespace McpPlacement {
/** The walk check of Moved into Out's "walk" ({checked, reached, cutOff, agentRadius, buildMs, why}); the sentence
    for the reply's message when any is cut off, else empty. Fewer than two pawn-blocking actors, or an area past
    100 m a side, are not checked. */
FString WalkCheck(const TArray<AActor *> &Moved, const TSharedPtr<FJsonObject> &Out);
} // namespace McpPlacement
