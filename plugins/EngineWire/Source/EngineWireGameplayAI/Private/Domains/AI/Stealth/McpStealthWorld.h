// Copyright (c) 2025 EngineWire Contributors
// The guards as placed in a level, their sight in that level's geometry, and the routes past them: a hidden route found
// by searching space and time, the careless walk along the nav path, each replayed through the guards' model at 10 Hz.
#pragma once

#include "Domains/AI/Stealth/McpStealth.h"
#include "Dom/JsonValue.h"

class UWorld;
class ULightComponent;
class ACharacter;
class FJsonObject;
struct FMcpRuleJudge;

namespace McpStealth {
struct FGuard {
  FString Name;
  AActor *Actor = nullptr;
  FSpec Spec;
  FVector Base = FVector::ZeroVector;
  double BaseYaw = 0;
  TArray<ULightComponent *> Lights; // the level's lights, as StealthGatherLights finds them
};

// The guards' sight of a target, in the level (the line traced on Visibility, ignoring the guard as its trace does),
// times the light the target stands in. Watched: the target's actor, if any.
double SeenBy(UWorld &World, const FGuard &Guard, const FVector &At, double Yaw, const FVector &Target, double HalfHeight, bool bCrouched, const AActor *Watched = nullptr);

// The senses in the level (McpStealthSenses.cpp), each as its Blueprint function does it.
// Every light component of every actor, in the order the Blueprint gathers them.
TArray<ULightComponent *> GatherLights(UWorld &World);
// Illuminance at At, lux: the ambient plus each visible light (directional, point, spot) its trace to At reaches.
double LuxAt(UWorld &World, const AActor *Guard, const TArray<ULightComponent *> &Lights, const FSpec &Spec, const FVector &At, const AActor *Watched);
// The mean lux over the body of a target centred at Centre with HalfHeight (its LightSamples points, BodyPoint).
double BodyLux(UWorld &World, const AActor *Guard, const TArray<ULightComponent *> &Lights, const FSpec &Spec, const FVector &Centre, double HalfHeight, const AActor *Watched);
// The footstep loudness the surface under At adds, dB.
double SurfaceDbAt(UWorld &World, const AActor *Guard, const FSpec &Spec, const FVector &At, const AActor *Watched);
// The physical surface type under At (FloorProbe down), INDEX_NONE over no floor.
int32 SurfaceTypeAt(UWorld &World, const AActor *Guard, const FVector &At, const AActor *Watched);
// How well a guard at At hears a sound of Level dB (at 1 m) made at Source by From (or nobody), 0..1.
double Listen(UWorld &World, const AActor *Guard, const FSpec &Spec, const FVector &At, const FVector &Source, double Level, const AActor *From);
// A guard's hearing of a target's footsteps at Target, moving at Speed.
double HeardBy(UWorld &World, const FGuard &Guard, const FVector &At, const FVector &Target, double Speed, bool bCrouched, const AActor *Watched = nullptr);

// A guard ticked by the model: posed while unaware, else facing where it last saw or heard the target; it looks,
// listens, and steps.
struct FSim {
  FState S;
  FVector At = FVector::ZeroVector, LastKnown = FVector::ZeroVector;
  double Yaw = 0, Peak = 0, Heard = 0;
  void Begin(const FGuard &Guard);
  void Tick(UWorld &World, const FGuard &Guard, const FVector &Target, double HalfHeight, bool bCrouched, double Speed);
};

struct FPlayer {
  double SneakSpeed = 300, WalkSpeed = 600, StandHeight = 88, CrouchHeight = 40, Cell = 50, Horizon = 90, BudgetSeconds = 10;
};

struct FRouteResult {
  bool bFound = false, bStartSeen = false, bTimedOut = false; // timed out: the search ran out of BudgetSeconds
  bool bHorizonCut = false; // the area's cells left room for less than the player's horizon: HorizonSeconds searched
  double HorizonSeconds = 0;
  double Seconds = 0, Length = 0, Peak = 0; // the replay's highest alertness of any guard
  int32 Walkable = 0, SeenAtStart = 0, Layers = 0;
  double Cell = 0;
  TArray<FVector> Points; // the route's turns, on the nav mesh
  FString Note;
  // With no route: how many cells a hidden walk from the start reached, and the one of them nearest the goal.
  int32 Reached = 0;
  FVector Closest = FVector::ZeroVector;
  double ClosestCm = -1;
};
// The earliest route from Start to Goal (on the nav mesh) a crouching player walks in which no guard, its sight cone
// widened by a margin, sees it at any search step or hears a step it takes; then replayed at 10 Hz through every guard's exact model.
FRouteResult HiddenRoute(UWorld &World, const TArray<FGuard> &Guards, const FVector &Start, const FVector &Goal, const FPlayer &Player);

struct FWalkResult {
  bool bPath = false, bCaught = false;
  double Seconds = 0, CaughtAt = -1, SuspectedAt = -1, HeardAt = -1, Peak = 0;
  FString By;
};
// The player walking upright along the nav path from Start to Goal, the guards ticked as it goes.
FWalkResult CarelessWalk(UWorld &World, const TArray<FGuard> &Guards, const FVector &Start, const FVector &Goal, const FPlayer &Player);

// The audit's light rule for a probe holding a guard's tuning (McpStealthJudgeLight.cpp): its compiled StealthLight
// held to the model's lux and factor with the target at spots each light reaches, on the guard's ground.
// The lights whose brightness a Blueprint cannot read, so the guard (and its model, which is the guard's) leaves it out:
// an IES profile (its brightness, multiplier and directional shape are not Blueprint readable), a rect light's source
// texture, and a rect light kept on the engine's legacy EV formula (bLightRequiresBrokenEVMath). Each: {light, why}.
TArray<TSharedPtr<FJsonValue>> UnreadLights(const TArray<ULightComponent *> &Lights);
void JudgeLight(UWorld &World, AActor &Probe, const FGuard &AsProbe, ACharacter &Target, const FVector &Ground, FMcpRuleJudge &Judge, int32 &Checks);
// The walls a sound from Source to Ears passes through: each blocking actor met (the guard and From never) by its
// Crossings, at least one, at most MaxWalls in all (McpStealthSenses.cpp).
int32 WallsBetween(UWorld &World, const AActor *Guard, const FVector &Ears, const FVector &Source, const AActor *From);
// The walls of Actor on the line from Ears to Source: the surfaces its Visibility-blocking parts are entered by along
// it (each part at most MaxWalls).
int32 Crossings(const AActor &Actor, const FVector &Ears, const FVector &Source);
// The hearing rule through walls (McpStealthJudgeLight.cpp): from where the probe stands, the raised spot (off the nav
// mesh, so no way round) behind the most walls of 16 bearings at three ranges, and the probe's StealthHear of a noise
// there that is heard only part way, held to the model; returns how many walls that noise came through.
int32 JudgeWalls(UWorld &World, AActor &Probe, const FSpec &Spec, FMcpRuleJudge &Judge, int32 &Checks);
// The replies' hiddenRoute and carelessWalk.
TSharedPtr<FJsonObject> RouteJson(const FRouteResult &Route);
TSharedPtr<FJsonObject> WalkJson(const FWalkResult &Walk);
} // namespace McpStealth
