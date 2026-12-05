// Copyright (c) 2025 EngineWire Contributors
// Game juice (manage_effect compile_juice, audit_juice): feedback bundles written onto an Actor Blueprint. Each event
// becomes Juice_<Name>(Magnitude, Location), which fires its layers at once: a Niagara burst, a camera shake, a hit
// pause and a sound. Magnitude (0 to 1) drives every layer through the law that makes its perceived intensity grow in
// step with it: the burst's size by Stevens' power law for apparent area (exponent 0.7, so size grows as m^(1/1.4)),
// the shake by trauma squared, the sound's amplitude by the sone scale (loudness doubles every 10 dB, so amplitude
// grows as m^(1/0.6)), the hit pause in proportion, and the pitch drops with weight, jittered for variety. Hit pauses
// never compound: the world is slowed once, the longer pause stands and JuiceRestore puts the dilation back.
// The model below is what the Blueprint's Juice function does; the audit holds the compiled function to it.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
struct FMcpRuleJudge;
class UBlueprint;
class UClass;
class UWorld;
class UNiagaraComponent;
class UNiagaraSystem;

namespace McpJuice {
// An authored burst's look at burst scale 1. compile_juice writes it into a Niagara system of the event's own
// (McpJuiceBurst.cpp) as user parameters its modules read, so it can be retuned on the system.
// How the burst is drawn: sparks (camera-facing sprites), streaks (sprites aligned to their motion and stretched along
// it), debris (tumbling static meshes), ring (sprites thrown out flat from a small ring, a shockwave in the ground
// plane) or trails (sparks each drawing a ribbon behind it, from a second emitter fed by their location events).
enum class EStyle : uint8 { Sparks, Streaks, Debris, Ring, Trails };
const TCHAR *StyleName(EStyle Style);
bool StyleOf(const FString &Name, EStyle &Out);

struct FLook {
  EStyle Style = EStyle::Sparks;
  FString Mesh = TEXT("/Engine/BasicShapes/Cube.Cube"); // debris: the static mesh each piece is
  double Stretch = 4;   // streaks: a sprite's length over its width
  double Spin = 540;    // debris: degrees a second a piece tumbles
  int32 Particles = 36;  // spawned at once; a call spawns Particles x scale^2, so the burst's density holds as it grows
  double Speed = 650;    // cm/s out of the cone
  double Spread = 180;   // the largest angle off +Z a particle flies, degrees (Add Velocity in Cone's Cone Angle; 180: every way)
  double Lifetime = 0.45, Size = 8, Drag = 3, Gravity = -980;  // s, cm (a sprite's side, scaled per call), 1/s, cm/s^2
  FLinearColor Color = FLinearColor(1.0f, 0.55f, 0.12f, 1.0f);
};

struct FEvent {
  FString Name;
  FString Burst;            // Niagara system path; empty for none
  double BurstSize = 1.0;   // the burst's scale at magnitude 1
  double Shake = 1.0;       // shake scale at magnitude 1; 0 for none
  double HitstopMs = 90.0;  // hit pause at magnitude 1, ms; 0 for none
  FString Sound;            // SoundBase path; empty for none
  double Loudness = 0.0;    // dB at magnitude 1
  double PitchDrop = 2.0;   // semitones lower at magnitude 1
  double PitchJitter = 1.0; // random semitones either way
  bool bAuthorBurst = false; // compile_juice authors the burst (burst left out), from Look
  FLook Look;
};

struct FShake {
  double Angle = 3.0;      // degrees of pitch and yaw at scale 1 (roll half)
  double Offset = 0.0;     // cm of movement at scale 1
  double Frequency = 15.0; // Perlin noise cycles a second
  double Duration = 0.35, BlendIn = 0.02, BlendOut = 0.25; // seconds
};

struct FSpec {
  TArray<FEvent> Events;
  double Dilation = 0.05; // world time dilation during a hit pause
  FShake Shake;
  FString ShakeClass; // a CameraShakeBase class; empty: compile_juice makes one
};

// What one call fires; a burst or a pause below its threshold does not fire.
struct FOut {
  double BurstScale = 0, ShakeScale = 0, Volume = 0, Hitstop = 0; // Hitstop in seconds
  double PitchLow = 1, PitchHigh = 1;                             // the band the jittered pitch lies in
  bool bBurst = false, bShake = false, bFreeze = false, bSound = false;
};

constexpr double RingRadius = 2.0; // cm off the burst's centre a ring's particles start
constexpr double AreaExponent = 0.7, LoudnessExponent = 0.6, FrameSeconds = 1.0 / 60.0;
constexpr int32 MaxEvents = 16;
inline const TCHAR *const Tag = TEXT("GameJuice");
inline const TCHAR *const PerlinPattern = TEXT("/Script/EngineCameras.PerlinNoiseCameraShakePattern");

// The Blueprint's variables: per event arrays (by event index), the shared tunables, the hit pause's state and the
// receipt of the last call (what it fired, for the audit and for debugging).
namespace Vars {
inline const TCHAR *const Names = TEXT("JuiceEvents"), *const Burst = TEXT("JuiceBurst"), *const BurstSize = TEXT("JuiceBurstSize"),
                          *const Shake = TEXT("JuiceShake"), *const Hitstop = TEXT("JuiceHitstop"), *const Sound = TEXT("JuiceSound"),
                          *const Loudness = TEXT("JuiceLoudness"), *const PitchDrop = TEXT("JuicePitchDrop"), *const PitchJitter = TEXT("JuicePitchJitter"),
                          *const Dilation = TEXT("JuiceDilation"), *const ShakeClass = TEXT("JuiceShakeClass"), *const Saved = TEXT("JuiceSavedDilation"),
                          *const Paused = TEXT("JuicePaused"), *const LastBurst = TEXT("JuiceLastBurst"), *const LastSound = TEXT("JuiceLastSound"),
                          *const LastBurstScale = TEXT("JuiceLastBurstScale"), *const LastShakeScale = TEXT("JuiceLastShakeScale"),
                          *const LastVolume = TEXT("JuiceLastVolume"), *const LastPitch = TEXT("JuiceLastPitch"), *const LastHitstop = TEXT("JuiceLastHitstop"),
                          *const BurstCount = TEXT("JuiceBurstCount"), *const BurstSprite = TEXT("JuiceBurstSprite"),
                          *const BurstSpeed = TEXT("JuiceBurstSpeed");
} // namespace Vars

// One event at Magnitude (clamped to 0..1), as the compiled Juice function plays it.
FOut Model(const FSpec &Spec, const FEvent &Event, double Magnitude);
// Juice_<Name>: the name must be an identifier.
FString FunctionOf(const FEvent &Event);
// The request's bundle over the defaults (one Hit event); false with an INVALID_ARGUMENT reason.
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
// The bundle the compiled class holds now (its defaults may have been edited); false when it holds none.
bool ReadClass(const UClass &Class, FSpec &Out);

// The recipe (tag GameJuice): the bundle's variables, Juice, JuiceRestore and one Juice_<Name> per event.
TSharedPtr<FJsonObject> Recipe(const FSpec &Spec);

// The camera shake class: a Blueprint of CameraShakeBase at Path whose root pattern is Perlin noise of Shake, made or
// brought up to date; null with a reason.
UClass *MakeShake(const FString &Path, const FShake &Shake, FString &OutWhy);
// A shake of Class played from C++ (no camera needed) at Scale for at most Seconds: the largest turn from rest,
// degrees, the largest move, cm, the turn over its last tenth of a second, and when it finished (-1 if it did not).
struct FShakeTrace {
  double PeakAngle = 0, PeakOffset = 0, TailAngle = 0, FinishedAt = -1;
};
FShakeTrace PlayShake(UClass &Class, double Scale, double Seconds);

// The event's burst authored as a Niagara system at PackageName (made, or rebuilt in place when compile_juice made it
// before): one CPU emitter, a burst of User.JuiceCount particles thrown out of a cone at User.JuiceSpeed, under gravity
// and drag, drawn as sprites; null with a reason, or where this engine cannot author one (McpJuiceBurst.cpp).
UNiagaraSystem *AuthorBurst(const FString &PackageName, const FEvent &Event, FString &OutWhy);
// The audit's flight rule on an authored burst advanced Seconds after a call at Scale from At: its particle count is
// the one commanded, each particle's speed and distance out are the look's throw under its drag and gravity, inside its
// cone (McpJuiceBurstCheck.cpp). False when the burst is not one compile_juice authored or is not readable.
// Live particles of a burst's CPU emitters; bOutReadable false when it has none (GPU ones are not read back).
int32 LiveParticles(UNiagaraComponent &Burst, bool &bOutReadable);
bool JudgeFlight(UNiagaraComponent &Burst, const FVector &At, double Throw, const FString &Name, FMcpRuleJudge &Judge, const TSharedPtr<FJsonObject> &Row);

// The audit's tuning rule: the bundle's numbers against the ranges juice is tuned in (McpJuiceModel.cpp).
void JudgeTuning(const FSpec &Spec, FMcpRuleJudge &Judge);
// The audit's shake and stacking rules on the shake class, played from C++, its trace into Out (McpJuiceShake.cpp).
void JudgeShake(UClass *Shake, FMcpRuleJudge &Judge, const TSharedPtr<FJsonObject> &Out);

// Niagara runs no system in an editor that does not render (-nullrhi): a bundle with a burst cannot be proved there,
// since its burst, flight and look rules would read an empty system as a broken one. False with the reason when this
// editor cannot prove Spec; a bundle without bursts proves anywhere (McpJuiceRenderer.cpp).
bool CanProveHere(const FSpec &Spec, FString &OutWhy);

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, FString &OutWhy, FString &OutCode);
} // namespace McpJuice
