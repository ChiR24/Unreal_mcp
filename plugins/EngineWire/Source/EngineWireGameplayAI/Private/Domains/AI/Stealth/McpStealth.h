// Copyright (c) 2025 EngineWire Contributors
// Stealth guards (manage_ai compile_stealth, audit_stealth): sight and alertness written onto a Pawn Blueprint and run
// at a fixed 10 steps a second. Each step the guard walks its patrol (a loop of ground points: a wait at each point,
// scanning to either side, then a walk to the next) while it is unaware, and otherwise stops and faces where it last
// saw its target. Sight: the target (StealthTarget, else the first player's pawn) is seen in full within the near
// range and focus cone, less toward the far range, by a factor at the edge of vision, by a factor when crouched, and not
// at all past the far range, outside the peripheral cone or behind anything a Visibility trace hits. Alertness rises
// with what is seen, and after a while unseen falls; it sets the state: unaware, suspicious, alerted (at the top, held
// until it falls to calm) and searching (after an alert, until it is gone). The model below is the Blueprint's step,
// step for step; the audit holds the compiled functions to it and searches the level for a route past the guards.
#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;
class UBlueprint;
class UClass;
class UEngineWireSubsystem;
class UWorld;
class FMcpBridgeWebSocket;

namespace McpStealth {
enum class EState : int32 { Unaware = 0, Suspicious = 1, Alerted = 2, Searching = 3 };

struct FSpec {
  double EyeHeight = 70, Near = 600, Far = 2000;                  // cm: the eye above the guard's location, the ranges
  double Focus = 30, Peripheral = 70, PeripheralFactor = 0.35;   // cone half-angles (degrees), the factor between them
  double CrouchFactor = 0.5;
  double Gain = 60, Decay = 15, Forget = 2;                       // alertness a second at full sight; a second when unseen; seconds unseen before it falls
  double SuspiciousAt = 30, AlertAt = 100, CalmAt = 50;           // alertness 0..AlertAt
  TArray<FVector> Route;                                          // ground points of a closed loop; fewer than 2: stands
  double Speed = 150, Wait = 2, ScanAngle = 45, ScanPeriod = 4, Phase = 0, GroundOffset = 88;
  int32 ForgetSteps() const { return FMath::RoundToInt(Forget / 0.1); }
};

struct FState {
  double Time = 0, Alertness = 0;
  int32 Unseen = 0;
  EState State = EState::Unaware;
  bool bChanged = false;
};

constexpr double StepSeconds = 0.1;

// The guard's place and yaw at patrol time T (Base: where it was placed, and its yaw); false when it stands.
bool Pose(const FSpec &Spec, double T, const FVector &Base, double BaseYaw, FVector &OutAt, double &OutYaw);
// The sight of a target at Target from a guard at At facing Yaw, the line already known clear (or not).
double Sight(const FSpec &Spec, const FVector &At, double Yaw, const FVector &Target, bool bCrouched, bool bClear);
// Whether the sight before the line is checked is above zero (the line need not be traced otherwise).
bool InView(const FSpec &Spec, const FVector &At, double Yaw, const FVector &Target);
// The yaw from At toward Point.
double Facing(const FVector &At, const FVector &Point);
// One step of alertness from what was seen.
void Step(const FSpec &Spec, double Seen, FState &S);
bool Same(const FState &Model, const FState &Real, FString &OutWhy);

FSpec Defaults();
// The request over the defaults; false with an INVALID_ARGUMENT reason.
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
bool CheckSpec(const FSpec &Spec, FString &OutWhy);
// What a compiled class (its defaults) or a placed guard holds; false when it holds no stealth.
bool ReadObject(const UClass &Class, const void *Object, FSpec &Out);
// What each placed guard of Class must show in the running game (compile_stealth keepPlayTest, McpStealthPlay.cpp).
TArray<FString> PlayFacts(UWorld &World, const UClass &Class);

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec);

// A spawned guard's compiled functions, called from C++.
FState ReadState(const AActor &Guard);
void WriteState(AActor &Guard, const FState &State);
bool CallStep(AActor &Guard, double Seen);
bool CallPose(AActor &Guard);
bool CallSee(AActor &Guard, double &OutSeen);
void WriteSpec(AActor &Guard, const FSpec &Spec, double BaseYaw);

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
bool HandleStealth(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpStealth
