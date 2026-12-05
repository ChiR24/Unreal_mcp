// Copyright (c) 2025 EngineWire Contributors
// Weapon handling (manage_combat compile_weapon_handling, audit_weapon_handling): a gun written onto a Character
// Blueprint and run at a fixed 60 steps a second. Fire modes (auto, semi, burst) at an exact rate: the cooldown keeps
// its fraction, so 700 rounds a minute fire 700 times a minute, not the 720 or 600 a whole-frame timer gives. A
// magazine with reloads (by key, and on an empty magazine). A recoil pattern (each shot's kick in pitch and yaw, in
// order) turned onto the controller's view and recovered after a delay; spread that blooms per shot and settles.
// Each shot leaves the muzzle zeroed: tilted up so that the round crosses the line of sight at zeroRange. With a
// projectile class it is spawned on that line and flies on its own Projectile Movement; without one the shot is a
// ballistic trace: the same flight cut into short segments, each traced, damage falling off with distance.
// The model below is what the Blueprint's WeaponStep does, step for step; the audit holds the compiled function to it.
#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;
class UBlueprint;
class UClass;
class UWorld;

namespace McpWeapon {
enum class EMode : int32 { Auto = 0, Semi = 1, Burst = 2 };

struct FSpec {
  EMode Mode = EMode::Auto;
  double Rpm = 600;
  int32 Burst = 3, Magazine = 30, ReloadFrames = 120;
  TArray<double> KickPitch, KickYaw; // per shot of the pattern, degrees; the pattern repeats
  int32 RecoverDelay = 6;            // frames after a shot before the view settles
  double Recover = 10;               // degrees a second the view settles back
  double SpreadBase = 0.4, SpreadPerShot = 0.25, SpreadMax = 3.0, SpreadDecay = 4.0; // cone half-angles, degrees (decay a second)
  double Damage = 25, FalloffNear = 2000, FalloffFar = 6000, FalloffMin = 0.5;      // the trace's damage
  // Flight: the round's muzzle speed (cm/s), the world's gravity times its scale (cm/s2, negative down), its top speed
  // (0: none) and life (s, 0: none). From the projectile's Projectile Movement when there is one.
  double Speed = 40000, GravityZ = -980, MaxSpeed = 0, Life = 3;
  double SightHeight = 0, ZeroRange = 5000, Range = 10000;
  double Zero = 0;               // the zeroing pitch the class holds
  FString Projectile;            // a projectile class path, or none for the ballistic trace
  FString Fire = TEXT("LeftMouseButton"), Reload = TEXT("R");
  double TargetHealth = 100;     // for time to kill
  double FramesPerShot() const { return 3600.0 / Rpm; }
};

struct FState {
  double Cooldown = 0, Spread = 0, RecoilPitch = 0, RecoilYaw = 0;
  int32 Ammo = 0, Reload = 0, Shot = 0, Burst = 0, Since = 0, Shots = 0;
  bool bHeld = false;
};

// One frame's input: the fire key held, the reload key pressed this frame.
struct FInput {
  bool bFire = false, bReload = false;
};

constexpr double StepSeconds = 1.0 / 60.0;
constexpr int32 MaxPattern = 64, MaxSegments = 32;

FState Initial(const FSpec &Spec);
// One frame; true when it fires.
bool Step(const FSpec &Spec, const FInput &In, FState &S);
bool Same(const FState &Model, const FState &Real, FString &OutWhy);

// Flight from the muzzle at Pitch degrees above level, stepped as Projectile Movement steps it (each step moves by
// v dt + a dt2 / 2, then v gains a dt and is held to MaxSpeed): (distance ahead, height) after each step.
TArray<FVector2D> Flight(const FSpec &Spec, double Pitch, double Dt, int32 Steps);
// Height of the round where it is Ahead cm along, by the flight (linear between steps); false past the flight's end.
bool HeightAt(const FSpec &Spec, double Pitch, double Ahead, double &OutHeight);
// The pitch (degrees) at which the round crosses the line of sight SightHeight above the bore at ZeroRange; false when
// no pitch up to 45 does.
bool ZeroAngle(const FSpec &Spec, double &OutPitch);
// The trace's damage at Distance.
double DamageAt(const FSpec &Spec, double Distance);
// Seconds from the first shot to the last of the shots that kill a target of TargetHealth at Distance (plus the flight).
double TimeToKill(const FSpec &Spec, double Distance, int32 &OutShots);

FSpec Defaults();
// The request over the defaults; false with an INVALID_ARGUMENT reason.
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
// A projectile class's flight (its Projectile Movement and lifespan) into Spec; false with why.
bool ReadProjectile(UClass &Projectile, FSpec &Spec, FString &OutWhy);
// What the compiled class holds now; false when it holds no weapon.
bool ReadClass(const UClass &Class, FSpec &Out);

// The recipe; Muzzle is the component the shot leaves from (none: the eyes), Zero the zeroing pitch.
TSharedPtr<FJsonObject> Recipe(const FSpec &Spec, const FString &Muzzle, double Zero);
// The fire key held and the reload key pressed (each its own recipe and tag).
TSharedPtr<FJsonObject> FireRecipe(const FString &Key);
TSharedPtr<FJsonObject> ReloadRecipe(const FString &Key);

FState ReadState(const AActor &Pawn);
void WriteState(AActor &Pawn, const FState &State);
bool Drive(AActor &Pawn, const FInput &In);

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
// The Play test facts (keepPlayTest) for every pawn of the class in the open level, and the player when it is one.
TArray<FString> PlayFacts(UWorld &World, const UClass &Class);
} // namespace McpWeapon
