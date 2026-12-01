// Copyright (c) 2025 EngineWire Contributors
// audit_arena (manage_level_structure): a combat space judged for play with the player's own pawn. The area is sampled
// as prove_reachable samples it (where the capsule stands on walkable floor, walks between cells and falls or jumps
// between surfaces). The main floor is the walk-connected surface the start stands on (else the largest). Rules: floor
// (its area at least minFloor m2), traps (no surface the player can fall or jump to from it lacks a way back: a soft
// lock), room (somewhere on it a disc of clearRadius is clear, by an exact distance transform over its cells), headroom
// (at most headroomShare of it under a ceiling lower than a jump needs), spawns (each stands where it can reach the main
// floor, spawnSpacing apart, and at least safeRadius from the start) and camera (with a Character Blueprint given, its
// spring-arm camera keeps the envelope over the main floor, as audit_camera_envelope judges it).
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpArena {
// For each cell of an Nx by Ny grid, the Euclidean distance (in cells) from its centre to the nearest cell that is not
// floor, the grid's outside counting as not floor (Felzenszwalb and Huttenlocher's two-pass transform).
TArray<double> Clearance(const TArray<bool> &Floor, int32 Nx, int32 Ny);

// Per group, whether it can come to Main along Edges (per group, the groups it reaches); Main itself does.
TArray<bool> ComesBack(const TArray<TArray<int32>> &Edges, int32 Main);

// The groups reachable from Main along Edges (per group, the groups it reaches) that cannot reach Main again.
TArray<int32> Trapped(const TArray<TArray<int32>> &Edges, int32 Main);

bool HandleAuditArena(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpArena
