// Copyright (c) 2025 EngineWire Contributors
// The call that mends a hand layout the walk check of a move cut pieces off in (McpPlacementWalk.h): compile_interior
// on the room the pieces stand in, asking for what the layout already holds, so it can be run as it is given.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

class FJsonObject;

namespace McpPlacement {
/**
 * Pulled up: a piece whose front stands this close to a larger piece it looks at, no taller than a table (a chair at a
 * table's side or end, a stool at a counter), is used from beside it, so it is walked to at a side. The walk check and
 * WalkFixCall judge it alike. This is the reading by shape, for a piece that declares nothing (below): a low cabinet
 * reads as a table, a tall bar table as a cabinet.
 */
constexpr double PulledUpGap = 30.0;  // cm at most from its front to the piece
constexpr double PulledUpTop = 110.0; // cm at most from the floor to that piece's top
inline bool IsPulledUp(double Gap, double Area, double OtherArea, double OtherTop) { return Gap <= PulledUpGap && Area < OtherArea && OtherTop <= PulledUpTop; }
/**
 * How a piece is used, declared on it as an actor tag: walked to at its front, at a side (a stool at a tall bar table),
 * or a wall (it bounds a room and is walked to never). compile_interior declares each floor piece it lays (its access),
 * build_environment's dungeon its walls, and set_transform's access declares or clears it. A declared piece is judged
 * as declared, whatever its shape: walked to as declared, and a wall of its room (ReadRoomShape) only when declared
 * one. One with none is judged by shape (IsPulledUp here, the wall shape in McpRoomShape.h).
 */
enum class EAccess : uint8 { Shape, Front, Side, Wall };
inline const TCHAR *const AccessFrontTag = TEXT("EngineWire.Use.Front");
inline const TCHAR *const AccessSideTag = TEXT("EngineWire.Use.Side");
inline const TCHAR *const AccessWallTag = TEXT("EngineWire.Use.Wall");
inline EAccess DeclaredAccess(const AActor &Actor) {
  return Actor.Tags.Contains(FName(AccessWallTag)) ? EAccess::Wall
         : Actor.Tags.Contains(FName(AccessSideTag)) ? EAccess::Side
         : Actor.Tags.Contains(FName(AccessFrontTag)) ? EAccess::Front
                                                       : EAccess::Shape;
}
inline void DeclareAccess(AActor &Actor, EAccess Access) {
  for (const TCHAR *Tag : {AccessFrontTag, AccessSideTag, AccessWallTag}) Actor.Tags.Remove(FName(Tag));
  if (Access != EAccess::Shape) Actor.Tags.Add(FName(Access == EAccess::Side ? AccessSideTag : Access == EAccess::Wall ? AccessWallTag : AccessFrontTag));
}
// Walked to at a side: declared so, or declaring nothing and pulled up by shape to the piece it looks at.
inline bool AtSide(const AActor &Actor, bool bLooks, double Gap, double Area, double OtherArea, double OtherTop) {
  const EAccess Access = DeclaredAccess(Actor);
  return Access == EAccess::Side || (Access == EAccess::Shape && bLooks && IsPulledUp(Gap, Area, OtherArea, OtherTop));
}
/**
 * compile_interior for Pieces (on the floor) and the actors of Moved standing on one of them, in the room the floor
 * under them makes (roomActor: its walls and doorways, McpRoomShape.h). What the layout holds is kept as the request:
 * a piece with its back or a side on a wall stays at a wall (place wall); a piece walked to at a side (AtSide)
 * faces what it looks at and stays near it, walked to at a side (access side); a piece whose front looks at another keeps facing it (one set with its front against it, not so close, since
 * its front is walked to); two set side by side, 30 cm or less apart, stay near; one standing on another stays on it. Null when no one floor holds them all, or past compile_interior's 24 items.
 */
TSharedPtr<FJsonObject> WalkFixCall(const TArray<const AActor *> &Pieces, const TArray<AActor *> &Moved);
} // namespace McpPlacement
