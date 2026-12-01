// Copyright (c) 2025 EngineWire Contributors
// The companion's Blueprint variables by name.
#pragma once

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"

namespace McpCompanion::Vars {
// Tunables (instance-editable).
inline const TCHAR *const Forward = TEXT("CompanionForward"), *const Right = TEXT("CompanionRight"), *const Arrive = TEXT("CompanionArrive");
inline const TCHAR *const RunAt = TEXT("CompanionRunAt"), *const Leash = TEXT("CompanionLeash"), *const Walk = TEXT("CompanionWalkSpeed");
inline const TCHAR *const Run = TEXT("CompanionRunSpeed"), *const Clearance = TEXT("CompanionClearance"), *const IdleAfter = TEXT("CompanionIdleAfter");
inline const TCHAR *const WanderRadius = TEXT("CompanionWanderRadius"), *const WanderSeconds = TEXT("CompanionWanderSeconds");
inline const TCHAR *const ViewAngle = TEXT("CompanionViewAngle"), *const SightRange = TEXT("CompanionSightRange"), *const Repath = TEXT("CompanionRepath");
inline const TCHAR *const HalfHeight = TEXT("CompanionHalfHeight"), *const Leader = TEXT("CompanionLeader");
inline const TCHAR *const MountReach = TEXT("CompanionMountReach"), *const SeatHeight = TEXT("CompanionSeatHeight"), *const DismountSide = TEXT("CompanionDismountSide");
// State.
inline const TCHAR *const Mode = TEXT("CompanionMode"), *const Still = TEXT("CompanionStill"), *const WanderClock = TEXT("CompanionWanderClock");
inline const TCHAR *const Speed = TEXT("CompanionSpeed"), *const Goal = TEXT("CompanionGoal"), *const Teleported = TEXT("CompanionTeleported");
inline const TCHAR *const Changed = TEXT("CompanionChanged"), *const LastGoal = TEXT("CompanionLastGoal"), *const Seen = TEXT("CompanionInSight");
inline const TCHAR *const Mounted = TEXT("CompanionMounted"), *const Rider = TEXT("CompanionRider"), *const Brain = TEXT("CompanionBrain");
} // namespace McpCompanion::Vars
