// Copyright (c) 2025 EngineWire Contributors
// Stealth guards (manage_ai compile_stealth, audit_stealth): sight and alertness written onto a Pawn Blueprint and run
// at a fixed 10 steps a second. Each step the guard walks its patrol (a loop of ground points: a wait at each point,
// scanning to either side, then a walk to the next) while it is unaware, and otherwise stops and faces where it last
// saw its target. Sight: the target (StealthTarget, else the first player's pawn) is seen in full within the near
// range and focus cone, less toward the far range, by a factor at the edge of vision, by a factor when crouched, and not
// at all past the far range, outside the peripheral cone or behind anything a Visibility trace hits; and by the light
// on the target's body (its illuminance in lux from the level's lights, averaged over points up it, McpStealthSenses.cpp):
// none in the dark, in full once lit. Hearing: the target's footsteps (louder the faster it goes, quieter crouched, by the surface it walks on)
// and the noises other Blueprints make (StealthHear), in decibels that fall with distance, lose a wall's worth through
// anything between and still come round it along the nav mesh. Alertness rises with what is seen and heard (sound alone
// up to a cap below the alarm), and after a while of neither falls; it sets the state: unaware, suspicious, alerted (at
// the top, held until it falls to calm) and searching (after an alert, until it is gone). The model below is the
// Blueprint's step, step for step; the audit holds the compiled functions to it and searches the level for a route past
// the guards.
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
  // Light: unseen at DarkLux and below (times DarkFactor), in full from LitLux, between them by the log of the lux.
  bool bLight = true;
  double DarkLux = 0.5, LitLux = 10, DarkFactor = 0, AmbientLux = 0;
  // The light on the target's body: the mean lux at LightSamples points spaced evenly up it, from BodySpan of its half
  // height below its centre to as far above (one point: its centre alone), each with its own distances and shadows.
  int32 LightSamples = 3;
  double BodySpan = 0.8;
  // Hearing (dB at 1 m): footsteps StepDb at StepSpeed, 20 dB less a tenfold slower, none at QuietSpeed or below,
  // CrouchDb crouched, SurfaceDb[surface type] on that surface, one footfall each Stride cm walked; heard from HearAt
  // dB, in full HearSpan above it, a wall costing WallDb; sound raises alertness HearGain a second at full (a footfall
  // by the seconds of walking it stands for), up to HearCap.
  bool bHear = true;
  double Stride = 75;
  double StepDb = 60, StepSpeed = 600, QuietSpeed = 10, CrouchDb = -20, HearAt = 30, HearSpan = 15, WallDb = 20, HearGain = 40, HearCap = 70;
  TArray<double> SurfaceDb;                                       // by EPhysicalSurface, 64 entries
  int32 ForgetSteps() const { return FMath::RoundToInt(Forget / 0.1); }
};

struct FState {
  double Time = 0, Alertness = 0;
  double Walked = 0; // cm the target has walked since its last footfall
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
// One step of alertness from what was seen and heard.
// Heard stands for HeardFor seconds of sound (a footfall: the walking it stands for; StepSeconds otherwise).
void Step(const FSpec &Spec, double Seen, double Heard, double HeardFor, FState &S);
// The target's footfalls in one step at Speed: how many land (S.Walked carries the rest of a stride over; none at
// QuietSpeed or below), and in OutFor the seconds of walking they stand for.
int32 Footfalls(const FSpec &Spec, double Speed, FState &S, double &OutFor);
// Light: the sight factor at Lux.
double LitFactor(const FSpec &Spec, double Lux);
// The body's light sample K (0..LightSamples-1) on a target centred at Centre with HalfHeight (0: not a Character).
FVector BodyPoint(const FSpec &Spec, const FVector &Centre, double HalfHeight, int32 K);
// Hearing: footsteps' loudness at 1 m (Silent when too slow), and how well a sound of Level dB is heard at Db there.
constexpr double Silent = -1000.0, FloorProbe = 300.0, SunReach = 200000.0;
// A sound through walls loses wallLoss for each thing in its way, counted up to MaxWalls.
constexpr int32 MaxWalls = 8;
// An actor in the way counts each wall of it the sound crosses: each surface it enters along the line, its blocking
// parts traced on their complex collision (front faces) one entry on from the last, CrossStep cm past it.
constexpr double CrossStep = 1.0;
constexpr int32 SurfaceTypes = 64; // EPhysicalSurface: Default and SurfaceType1..62, and its Max
double StepLevel(const FSpec &Spec, double Speed, bool bCrouched, double SurfaceDb);
double Hearing(const FSpec &Spec, double Db);
double Log10(double A);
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
bool CallStep(AActor &Guard, double Seen, double Heard, double HeardFor);
bool CallNamed(AActor &Guard, const TCHAR *Function);
bool CallHear(AActor &Guard, const FVector &At, double Level);
// StealthLight at At with Watched as the target; its lux and sight factor.
bool CallLight(AActor &Guard, const FVector &At, AActor *Watched, double &OutLux, double &OutLit);
// StealthBodyLight on a target centred at At with HalfHeight; the body's mean lux and its sight factor.
bool CallBodyLight(AActor &Guard, const FVector &At, double HalfHeight, AActor *Watched, double &OutLux, double &OutLit);
bool CallPose(AActor &Guard);
bool CallSee(AActor &Guard, double &OutSeen);
void WriteSpec(AActor &Guard, const FSpec &Spec, double BaseYaw);

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
bool HandleStealth(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpStealth
