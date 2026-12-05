// Copyright (c) 2025 EngineWire Contributors
// The companion in a level: the camera's sight of a point in the level's geometry, and a leader walked over the nav
// mesh with the companion played behind it through the model at 10 Hz.
#pragma once

#include "Domains/AI/Companion/McpCompanion.h"

class UWorld;

namespace McpCompanion {
// Whether the camera at Eye looking along Forward sees Point: its cone and reach, then the line on Visibility, the
// companion (Ignore) left out as its own trace leaves itself out.
bool SeenInLevel(UWorld &World, const FSpec &Spec, const AActor *Ignore, const FVector &Point, const FVector &Eye, const FVector &Forward);

struct FLeader {
  double Speed = 450, HalfHeight = 88, Radius = 2500, EyeHeight = 64;
  int32 Stops = 5, Seed = 1;
  double SettleSeconds = 6;
};

struct FFollowResult {
  bool bRan = false;
  FString Note;
  double Seconds = 0, MaxLag = 0, WorstSettle = 0; // the longest a stop took to settle, seconds
  int32 Stops = 0, Settled = 0, Teleports = 0, Yields = 0, Wanders = 0, LongestBlock = 0; // in steps
  int32 OffNav = 0;                                                                      // teleports that found no nav mesh
  TArray<FVector> Route;
};
// The leader from Start to Stops seeded reachable points and a pause at each (long enough to idle and wander), the
// companion starting at its slot and acting as the Blueprint does: teleported onto the nav mesh, else moved along the
// nav path to its goal at the speed it chose, repathing as its Think does.
FFollowResult Follow(UWorld &World, const FSpec &Spec, const FVector &Start, const FLeader &Leader);
} // namespace McpCompanion
