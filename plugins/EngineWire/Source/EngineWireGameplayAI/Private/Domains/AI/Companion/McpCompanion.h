// Copyright (c) 2025 EngineWire Contributors
// Companions, pets and mounts (manage_ai compile_companion, audit_companion): a Character Blueprint that keeps a slot
// beside its leader (a set actor, else the first player's pawn), run at 10 steps a second. Each step it decides, in
// this order: a companion far past its leash, where the player's camera sees neither it nor its slot, is teleported
// to the slot; one in the leader's way (ahead of a moving leader, within the clearance of its line) steps aside;
// once the leader has stood still a while it wanders near it (a pet's idle), unless it is far behind; otherwise it walks to its slot, runs when
// far behind, and settles on arrival. It moves on the nav mesh through its AI controller at the speed it chose. A
// mount can also be ridden: a key near it seats the player on it and hands it the player's control, and again sets
// the player down beside it. The model below is the Blueprint's decision, operation for operation; the audit holds
// the compiled functions to it and plays the companion behind a walking leader on the level's nav mesh.
#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;
class UBlueprint;
class UClass;
class UEngineWireSubsystem;
class UWorld;
class FMcpBridgeWebSocket;

namespace McpCompanion {
enum class EMode : int32 { Settled = 0, Walk = 1, Run = 2, Wander = 3, Teleport = 4, Yield = 5 };

constexpr double StepSeconds = 0.1;
constexpr double StillSpeed = 10.0; // cm/s: a leader slower than this stands still

struct FSpec {
  double Forward = -200, Right = 150;          // the slot in the leader's frame, cm
  double Arrive = 75, RunAt = 600, Leash = 2500; // cm
  double Walk = 300, Run = 700;                // cm/s
  double Clearance = 120;                      // cm either side of a moving leader's line
  double IdleAfter = 3, WanderRadius = 400, WanderSeconds = 4;
  double ViewAngle = 90, SightRange = 20000;   // the player's camera: full cone angle, degrees; reach, cm
  double Repath = 100, HalfHeight = 88;
  bool bMount = false;
  double MountReach = 250, SeatHeight = 110, DismountSide = 150;
};

struct FInput {
  FVector Here = FVector::ZeroVector, LeaderAt = FVector::ZeroVector, Wander = FVector::ZeroVector;
  double LeaderYaw = 0, LeaderSpeed = 0;
  bool bSeenHere = false, bSeenSlot = false;
};

struct FState {
  int32 Mode = 0;
  double Still = 0, WanderClock = 0, Speed = 0;
  FVector Goal = FVector::ZeroVector;
  bool bTeleported = false, bChanged = false;
};

// Where the slot is for a leader at LeaderAt facing Yaw.
FVector Slot(const FSpec &Spec, const FVector &LeaderAt, double Yaw);
// One step's decision.
void Decide(const FSpec &Spec, const FInput &In, FState &S);
// Whether Point is within the camera's cone and reach (the line is traced only then).
bool InCone(const FSpec &Spec, const FVector &Point, const FVector &Eye, const FVector &Forward);
bool Same(const FState &Model, const FState &Real, FString &OutWhy);

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
bool CheckSpec(const FSpec &Spec, FString &OutWhy);
// What a compiled class (its defaults) or a placed companion holds; false when it holds no companion.
bool ReadObject(const UClass &Class, const void *Object, FSpec &Out);
// What each placed companion of Class must show in the running game (compile_companion keepPlayTest, McpCompanionPlay.cpp).
TArray<FString> PlayFacts(UWorld &World, const UClass &Class);

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec);
// A mount's key, polled on the first player's controller, and its CompanionMount and CompanionDismount.
TSharedPtr<FJsonObject> MountRecipe(const FString &Key);

// A spawned companion's compiled functions, called from C++.
FState ReadState(const AActor &Companion);
void WriteState(AActor &Companion, const FState &State);
bool CallDecide(AActor &Companion, const FInput &In);
bool CallSeen(AActor &Companion, const FVector &Point, const FVector &Eye, const FVector &Forward, bool &OutSeen);
bool CallSlot(AActor &Companion, const FVector &LeaderAt, double Yaw, FVector &OutSlot);
void WriteSpec(AActor &Companion, const FSpec &Spec);

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
bool HandleCompanion(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpCompanion
