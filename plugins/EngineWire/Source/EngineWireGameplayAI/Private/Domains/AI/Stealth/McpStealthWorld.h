// Copyright (c) 2025 EngineWire Contributors
// The guards as placed in a level, their sight in that level's geometry, and the routes past them: a hidden route found
// by searching space and time, the careless walk along the nav path, each replayed through the guards' model at 10 Hz.
#pragma once

#include "Domains/AI/Stealth/McpStealth.h"

class UWorld;

namespace McpStealth {
struct FGuard {
  FString Name;
  AActor *Actor = nullptr;
  FSpec Spec;
  FVector Base = FVector::ZeroVector;
  double BaseYaw = 0;
};

// The guards' sight of a target, in the level (the line traced on Visibility, ignoring the guard as its trace does).
double SeenBy(UWorld &World, const FGuard &Guard, const FVector &At, double Yaw, const FVector &Target, bool bCrouched);

// A guard ticked by the model: posed while unaware, else facing where it last saw the target; it looks, and steps.
struct FSim {
  FState S;
  FVector At = FVector::ZeroVector, LastKnown = FVector::ZeroVector;
  double Yaw = 0, Peak = 0;
  void Begin(const FGuard &Guard);
  void Tick(UWorld &World, const FGuard &Guard, const FVector &Target, bool bCrouched);
};

struct FPlayer {
  double SneakSpeed = 300, WalkSpeed = 600, StandHeight = 88, CrouchHeight = 40, Cell = 50, Horizon = 90, BudgetSeconds = 10;
};

struct FRouteResult {
  bool bFound = false, bStartSeen = false, bTimedOut = false; // timed out: the search ran out of BudgetSeconds
  double Seconds = 0, Length = 0, Peak = 0; // the replay's highest alertness of any guard
  int32 Walkable = 0, SeenAtStart = 0, Layers = 0;
  double Cell = 0;
  TArray<FVector> Points; // the route's turns, on the nav mesh
  FString Note;
};
// The earliest route from Start to Goal (on the nav mesh) a crouching player walks in which no guard, its sight cone
// widened by a margin, sees it at any search step; then replayed at 10 Hz through every guard's exact model.
FRouteResult HiddenRoute(UWorld &World, const TArray<FGuard> &Guards, const FVector &Start, const FVector &Goal, const FPlayer &Player);

struct FWalkResult {
  bool bPath = false, bCaught = false;
  double Seconds = 0, CaughtAt = -1, SuspectedAt = -1, Peak = 0;
  FString By;
};
// The player walking upright along the nav path from Start to Goal, the guards ticked as it goes.
FWalkResult CarelessWalk(UWorld &World, const TArray<FGuard> &Guards, const FVector &Start, const FVector &Goal, const FPlayer &Player);
} // namespace McpStealth
