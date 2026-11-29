// Copyright (c) 2025 EngineWire Contributors
// The call that mends a hand layout the walk check of a move cut pieces off in (McpPlacementWalk.h): compile_interior
// on the room the pieces stand in, asking for what the layout already holds, so it can be run as it is given.
#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;

namespace McpPlacement {
/**
 * Pulled up: a piece whose front stands this close to a larger piece it looks at, no taller than a table (a chair at a
 * table's side or end, a stool at a counter), is used from beside it, so it is walked to at a side. The walk check and
 * WalkFixCall judge it alike. Geometry is all they read: a low cabinet reads as a table, a tall table as a cabinet.
 */
constexpr double PulledUpGap = 30.0;  // cm at most from its front to the piece
constexpr double PulledUpTop = 110.0; // cm at most from the floor to that piece's top
inline bool IsPulledUp(double Gap, double Area, double OtherArea, double OtherTop) { return Gap <= PulledUpGap && Area < OtherArea && OtherTop <= PulledUpTop; }
/**
 * compile_interior for Pieces (on the floor) and the actors of Moved standing on one of them, in the room the floor
 * under them makes (roomActor: its walls and doorways, McpRoomShape.h). What the layout holds is kept as the request:
 * a piece with its back or a side on a wall stays at a wall (place wall); a piece pulled up to another (IsPulledUp)
 * faces it and stays near it, walked to at a side (access side); a piece whose front looks at another keeps facing it (one set with its front against it, not so close, since
 * its front is walked to); two set side by side, 30 cm or less apart, stay near; one standing on another stays on it. Null when no one floor holds them all, or past compile_interior's 24 items.
 */
TSharedPtr<FJsonObject> WalkFixCall(const TArray<const AActor *> &Pieces, const TArray<AActor *> &Moved);
} // namespace McpPlacement
