// Copyright (c) 2025 EngineWire Contributors
// Camera envelopes (manage_character compile_camera_envelope, audit_camera_envelope): a Character's spring-arm camera
// judged everywhere the player can stand in an area and in every direction it can look. At each stand point (the
// surfaces prove_reachable samples, with the pawn's own capsule) and each view (yaws all round, the pitches asked),
// the camera goes where USpringArmComponent::UpdateDesiredArmLocation puts it: from the arm's origin (its location plus
// TargetOffset) back along the view by TargetArmLength, out by SocketOffset turned with the view, then swept with a
// ProbeSize sphere on ProbeChannel and stopped at the first block. There the view is judged: crushed (the arm kept less
// than minArmFraction of its length), occluded (the pawn's head hidden from the camera on Visibility), clipping (the
// near plane inside something), and pops (the arm's length jumps by more than popCm between neighbouring yaws).
// The compiler picks the longest arm, and the probe and socket height, that keep the area's coverage; the audit also
// spawns the class and ticks its real spring arm at sampled views, holding the engine's camera to this model.
#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"

class AActor;
class FJsonObject;
class UBlueprint;
class USpringArmComponent;
class UWorld;
namespace McpReach {
struct FGraph;
}

namespace McpCamEnvelope {
struct FRig {
  double ArmLength = 300, Probe = 12;
  FVector SocketOffset = FVector::ZeroVector, TargetOffset = FVector::ZeroVector, ArmRelative = FVector::ZeroVector;
  TEnumAsByte<ECollisionChannel> Channel = ECC_Camera;
  bool bCollision = true;
  double HalfHeight = 88, Radius = 34; // the pawn's capsule
};

struct FOptions {
  TArray<double> Pitches = {-45, -20, 0, 20};
  int32 Yaws = 12;
  double MinFraction = 0.4, Coverage = 0.9, PopCm = 150, NearClip = 10, PopShare = 0.05;
};

struct FTally {
  int32 Points = 0, Views = 0, Crushed = 0, Occluded = 0, Clipping = 0, PopPairs = 0, Pops = 0;
  double MeanLength = 0;
  TArray<TPair<FString, FString>> Faults; // (rule, where), the first few of each rule
  double Kept() const { return Views > 0 ? 1.0 - double(Crushed) / Views : 0.0; }
  bool Holds(const FOptions &O) const { return Views > 0 && Kept() >= O.Coverage && Occluded == 0 && Clipping == 0 && Pops <= O.PopShare * PopPairs; }
};

// Where the camera ends for a pawn at Pawn looking along View; OutLength the arm it kept.
FVector EndOf(const UWorld &World, const FRig &Rig, const FVector &Pawn, const FRotator &View, const AActor *Ignore, double &OutLength);
// Every view at every point, judged.
FTally Evaluate(const UWorld &World, const FRig &Rig, const TArray<FVector> &Pawns, const FOptions &Options, const AActor *Ignore);

// The spring arm of a Character Blueprint (its own component, a parent Blueprint's, or a native one; bOutOwn: one this
// Blueprint's defaults can change) and the rig it holds; null with why.
USpringArmComponent *ArmOf(UBlueprint &Blueprint, FString &OutWhy, bool *bOutOwn = nullptr);
FRig RigOf(UBlueprint &Blueprint, const USpringArmComponent &Arm);

// Where the stand points were reached from: the actors or points named (from, else the area's player starts), and how
// many surfaces in the area no move from them reaches (left unjudged). bBudget: the time ran out before every jump
// between surfaces was tried, so every surface was judged and From is empty.
struct FStandNote {
  TArray<FString> From;
  int32 Unreached = 0;
  bool bBudget = false;
};

// Per walk group of Graph: whether a walk, fall or jump from the nodes From reaches it, breadth first. Every group when
// From is empty, or when the time ran out before every jump was tried (Graph.bBudget): a group no move was found to may
// still be reached, and leaving it out would pass a camera, or fit an arm, without judging it.
TArray<bool> Reached(const McpReach::FGraph &Graph, const TArray<int32> &From);

// The area the payload names: area (an actor's or volume's bounds), else center and extent; false with why and code.
bool AreaOf(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FBox &OutArea, FString &OutWhy, FString &OutCode);
// Where a pawn of the class stands in the area the payload names (area: a volume or actor's bounds, or center and
// extent); false with why and an error code.
// Only the surfaces the pawn reaches from where it starts (walks, falls and jumps): from, else the area's player starts;
// with neither, every surface.
bool StandPoints(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, TArray<FVector> &Out, FBox &OutArea, FString &OutWhy, FString &OutCode,
                 FStandNote *OutNote = nullptr);
FOptions OptionsOf(const TSharedPtr<FJsonObject> &Payload);

// compile_camera_envelope: the rig (made when the Blueprint has none) set to the longest arm the area allows.
TSharedPtr<FJsonObject> Compile(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
} // namespace McpCamEnvelope
