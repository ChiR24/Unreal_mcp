// Copyright (c) 2025 EngineWire Contributors
// The call that mends a hand layout the walk check of a move cut pieces off in (McpPlacementWalk.h): compile_interior
// on the room the pieces stand in, asking for what the layout already holds, so it can be run as it is given.
#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;

namespace McpPlacement {
/**
 * compile_interior for Pieces (on the floor) and the actors of Moved standing on one of them, in the room the floor
 * under them makes (roomActor: its walls and doorways, McpRoomShape.h). What the layout holds is kept as the request:
 * a piece with its back or a side on a wall stays at a wall (place wall); of two set front to front a step or less
 * apart (a chair pulled up to a desk), the smaller faces the other and stays near it, walked to at a side (access
 * side); a piece whose front looks at another keeps facing it (one set with its front against it, not so close, since
 * its front is walked to); two set side by side, 30 cm or less apart, stay near; one standing on another stays on it. Null when no one floor holds them all, or past compile_interior's 24 items.
 */
TSharedPtr<FJsonObject> WalkFixCall(const TArray<const AActor *> &Pieces, const TArray<AActor *> &Moved);
} // namespace McpPlacement
