// Copyright (c) 2025 EngineWire Contributors
// A floor's room as the walls standing on it make it: the floor inside them, the walls, and the doorways left in them.
// Read by compile_interior and audit_interior for a roomActor, and by the walk check of a move to name the room the
// moved pieces stand in.
#pragma once

#include "CoreMinimal.h"

class AActor;
class UWorld;

namespace McpPlacement {
/** A way into the room: a span of a side's wall line where nothing stands on the floor. */
struct FRoomGap {
  FVector2D Center = FVector2D::ZeroVector; // on the room's inside edge
  double Width = 0.0;
};

struct FRoomShape {
  FVector2D Min = FVector2D::ZeroVector; // the floor inside the walls
  FVector2D Max = FVector2D::ZeroVector;
  double FloorZ = 0.0;   // the floor actor's top
  TArray<FString> Walls; // the walls the room was taken inside, those in levels the caller may see named
  int32 WallCount = 0;   // and how many there were in all
  TArray<FRoomGap> Gaps; // the doorways: none when no side is walled (a bare floor is no room)
};

/**
 * The room on Floor. Each side of the floor is moved in to the inner face of the walls along it: a wall is a solid
 * standing on the floor and lying along a side with at most 100 cm of floor between it and that side's edge, that is
 * declared a wall (McpWalkFix.h: set_transform's access wall, a dungeon's walls) or, declaring nothing, has a wall's
 * shape: at least 150 cm tall, thin (60 cm at most) and at least three times as long as it is thin (a wardrobe set
 * against a wall is not that thin and long, a pillar not thin; neither is a wall). A piece declared walked to (front or
 * side, as compile_interior declares the pieces it lays) is never a wall, though it be shaped like one. A doorway is
 * a span of a walled side, 60 cm wide or more, where nothing at all stands on the floor across the wall line (a sill
 * under a window, a low wall end or a piece set in the gap closes it; a lintel over a door does not stand on the
 * floor): measured on the room's inside edge. A side with no wall on it, in a room walled on another, is open: a
 * doorway its whole length. False when Floor draws nothing.
 */
ENGINEWIRE_API bool ReadRoomShape(UWorld *World, const AActor &Floor, FRoomShape &Out);
} // namespace McpPlacement
