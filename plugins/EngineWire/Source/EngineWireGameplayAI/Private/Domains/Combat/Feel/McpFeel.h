// Copyright (c) 2025 EngineWire Contributors
// Combat feel (manage_combat compile_combat_feel, audit_combat_feel): a melee moveset written onto a Character Blueprint as
// frame data and run at a fixed 60 steps a second. Each move has startup, active and recovery frames; while active it
// strikes every target in a horizontal arc of its range in front of the pawn (within its height), once per swing:
// ApplyDamage, a launch for a Character, a hit pause (the pawn and what it hit slowed for hitstop frames) and camera
// trauma that a shake reads as trauma squared. A press is buffered for some frames; inside a move's cancel window a
// buffered input chains into the move its chain names, and from idle the input starts its own move.
// The model below is what the Blueprint's CombatStep does, step for step; the audit holds the compiled function to it.
#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;
class FProperty;
class UBlueprint;
class UClass;
class UWorld;
namespace McpPlayTests {
struct FPress;
}

namespace McpFeel {
struct FMove {
  FString Name;
  int32 Startup = 4, Active = 3, Recovery = 12;
  int32 CancelFrom = 0, CancelTo = 0; // frames from the move's first, inclusive
  double Damage = 10, Range = 150, Arc = 100, Height = 120, Knock = 300, Lift = 0;
  int32 Hitstop = 6;
  double Shake = 0.25;
  TArray<int32> Chain; // per input: the move a buffered press cancels into, or -1
  int32 Total() const { return Startup + Active + Recovery; }
};

struct FSpec {
  TArray<FMove> Moves;
  TArray<FString> Keys;  // per input
  TArray<int32> Starts;  // per input: the move it starts from idle, or -1
  int32 Buffer = 8;      // frames a press waits
  double ShakeAngle = 4.0, ShakeDecay = 1.0, FreezeDilation = 0.05;
  FString TargetClass = TEXT("/Script/Engine.Pawn");
  // A variable of the pawn (teamVariable): a target of the class that declares it (TeamClass, the pawn's side and its
  // rivals' kind) is struck only when its value differs from the pawn's own, so a side never hits itself; a target not
  // of that class has no side and is struck (a boss, a monster). Empty strikes every target.
  FString TeamVariable;
  FString TeamClass;
};

struct FState {
  int32 Move = INDEX_NONE, Frame = 0, Buffered = INDEX_NONE, BufferAge = 0, Freeze = 0, Hits = 0;
  double Trauma = 0;
  TArray<int32> HitThisSwing; // target indices
  TArray<int32> Frozen;       // target indices slowed by the current hit pause
};

constexpr double StepSeconds = 1.0 / 60.0;
constexpr int32 MaxMoves = 12, MaxInputs = 4;

// Targets the move strikes this frame, by index, in the world's order.
using FShape = TFunctionRef<TArray<int32>(int32 Move)>;

void Step(const FSpec &Spec, int32 Input, FShape InShape, FState &S);
// Whether a target whose body's centre is at Offset from the pawn (whose forward vector is Forward) lies in Move's arc:
// the arc faces that centre, and range and height are measured to the body, Body being its root component's box extent
// (a boss twice a hero's size is struck at its side and its middle, not only where its centre is).
bool InArc(const FMove &Move, const FVector &Forward, const FVector &Offset, const FVector &Body = FVector::ZeroVector);
// A target's body for InArc: its root component's box extent, as Get Component Bounds reads it; none without a root.
FVector BodyOf(const AActor &Target);
// Where that body's centre is: its root component's bounds origin, which a mesh root with its pivot off its middle moves
// off the actor's location; the actor's location without a root.
FVector CentreOf(const AActor &Target);
bool Same(const FState &Model, const FState &Real, FString &OutWhy);
// The default moveset: a three-hit light string and a heavy finisher.
FSpec Defaults();
// The request's moveset and tunables over the defaults; false with an INVALID_ARGUMENT reason.
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
// The moveset the compiled class holds now (its defaults may have been edited); false when it holds none.
bool ReadClass(const UClass &Class, FSpec &Out);

// The team variable Name of Class when it is one a team may be: an Int, Byte (no enum), Bool, Name or String variable the
// Blueprint can read. Null otherwise, with the reason.
const FProperty *TeamProperty(const UClass &Class, const FString &Name, FString &OutWhy);
// The KismetMathLibrary/KismetStringLibrary function (and its library) that is true when two values of Team differ.
TPair<FString, FString> TeamDiffers(const FProperty &Team);
// The class that declares Pawn's team variable (its generated class when a Blueprint declares it); null without one.
UClass *TeamClassOf(const FSpec &Spec, const AActor &Pawn);
// Whether Pawn may strike Target: no team variable in Spec, Target is not of the team class, or its value differs.
bool Rivals(const FSpec &Spec, const AActor &Pawn, const AActor &Target);
// Target's value of the team variable (when it is of the team class) made Pawn's own (bSame) or another one.
void SetTeam(const FSpec &Spec, const AActor &Pawn, AActor &Target, bool bSame);
// A class an actor of Want is placed from: Want itself, or where Want is abstract (a base that declares the team
// variable, say) Pawn when it is one of Want, else the first loaded class under Want, by path, that is not abstract.
// Null when Want is null or no such class is loaded.
UClass *PlaceableOf(UClass *Want, UClass &Pawn);

// The recipe; Camera is the component variable the shake turns (none when empty); Team is Spec's team variable on its team
// class (null without one).
TSharedPtr<FJsonObject> Recipe(const FSpec &Spec, const FString &Camera, const FProperty *Team);
// One input's recipe (its own tag): the key's press becomes the pending input Input.
TSharedPtr<FJsonObject> InputRecipe(int32 Input, const FString &Key);

// The placed pawn driven from C++: state read and written through its variables, CombatStep called with an input.
FState ReadState(const AActor &Pawn, const TArray<AActor *> &Targets);
void WriteState(AActor &Pawn, const FState &State, const TArray<AActor *> &Targets);
bool Drive(AActor &Pawn, int32 Input);

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
// The Play test facts (keepPlayTest) for every pawn of the class in the open level, and the player when it is one; with
// the pawn the player drives, the press the test makes (OutInputs) and the model's trajectory from it.
TArray<FString> PlayFacts(UWorld &World, const UClass &Class, TArray<McpPlayTests::FPress> &OutInputs);
} // namespace McpFeel
