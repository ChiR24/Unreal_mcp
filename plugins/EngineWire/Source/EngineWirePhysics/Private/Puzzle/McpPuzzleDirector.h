// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Puzzle/McpPuzzlePlan.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UBlueprint;
class UMaterialInterface;
class UPrimitiveComponent;

// The puzzle in the level (McpPuzzleBuild.cpp) and its director Blueprint (McpPuzzleRecipe.cpp), plain engine nodes:
//   every tick, a plate is pressed while a crate (tagged CrateTag) rests on it; a gate stands shut, or sinks out of the
//   way while every plate of its own is pressed; a bridge's plank starts to simulate, falling about its hinge, once its
//   plate is pressed.
//   When the world holds probe characters (only a kept Play test brings them), the director also replays the plan: at
//   its time each shove sets the crate on its new spot, and each jump sets a probe on the takeoff point and launches it
//   at the proven speed, holding its input forward through the flight when the jump was proven only so (the director
//   ticks before each probe's movement, so the input reaches every step of it); where each probe comes down is kept in
//   PuzzleProbe<k>X/Y/Z for the test to judge, and the probe is parked again out of the way.
namespace McpPuzzle
{
namespace Vars
{
constexpr const TCHAR* PlateX = TEXT("PuzzlePlateX");
constexpr const TCHAR* PlateY = TEXT("PuzzlePlateY");
constexpr const TCHAR* PlateZ = TEXT("PuzzlePlateZ");
constexpr const TCHAR* PlateHalf = TEXT("PuzzlePlateHalf");
constexpr const TCHAR* CrateHalf = TEXT("PuzzleCrateHalf");
constexpr const TCHAR* Pressed = TEXT("PuzzlePressed");
constexpr const TCHAR* Gates = TEXT("PuzzleGates");
constexpr const TCHAR* Planks = TEXT("PuzzlePlanks");
constexpr const TCHAR* Start = TEXT("PuzzleReplayStart");
constexpr const TCHAR* Done = TEXT("PuzzleDone");
constexpr const TCHAR* Best = TEXT("PuzzleBest");
constexpr const TCHAR* BestDist = TEXT("PuzzleBestDist");
constexpr const TCHAR* ProbePrefix = TEXT("PuzzleProbe");
constexpr const TCHAR* Build = TEXT("Puzzle"); // PuzzleBuild and PuzzleLevelBuild (McpPhysicsDirector::AddBuildVariables)
} // namespace Vars

struct FReplayStep
{
    double At = 0.0;
    bool bJump = false;
    bool bHold = false;       // the input held forward through the flight
    bool bMovesCrate = false; // a shove, or a step jump's crate set at the edge first
    FVector CrateFrom = FVector::ZeroVector, CrateTo = FVector::ZeroVector;
    int32 Probe = -1;
    FVector Takeoff = FVector::ZeroVector, Launch = FVector::ZeroVector, Facing = FVector::ZeroVector, Park = FVector::ZeroVector;
};

struct FDirectorData
{
    TArray<FVector> PlateTop;
    double PlateHalf = 0.0, CrateHalf = 0.0;
    TArray<FVector> GateClosed;
    TArray<double> GateDrop;
    TArray<TArray<int32>> GatePlates;
    TArray<int32> BridgePlate;
    FString ProbeClass;
    TArray<FReplayStep> Steps;
    int32 Probes = 0;
    double EndsAt = 0.0; // game seconds by which every probe is down and every plank the replay drops is at rest
};

TSharedPtr<FJsonObject> DirectorRecipe(const FDirectorData& D);

/** One block of the puzzle as it will stand in the level: a cube scaled to Size (cm). */
struct FBlock
{
    FString Label;
    FVector At = FVector::ZeroVector;
    FRotator Turn = FRotator::ZeroRotator;
    FVector Size = FVector(100.0);
};

/** The puzzle as it will be placed, worked out before anything is written: each element's block (labels
 *  <prefix>_<name>, a plank's hinge <prefix>_<name>_Hinge), each bridge's proven fit, the director's data and the
 *  replay of the plan with the probes' park points. */
struct FLayout
{
    TArray<FBlock> Crates, Plates, Gates, Planks;
    TArray<FBridgeFit> Fits;
    TArray<FString> Hinges;
    FDirectorData Data;
    TArray<FVector> Parks;
    TArray<FString> Labels() const;
};

enum ELook : uint8
{
    LookCrate,
    LookPlate,
    LookGate,
    LookBridge,
    LookCount
};

/** The layout of Spec's elements for the puzzle Prefix, and the replay of Plan in it under the level's gravity WorldG. */
FLayout LayoutOf(const FSpec& Spec, const FMoves& M, const FPlan& Plan, const FString& Prefix, double WorldG);

struct FBuilt
{
    TArray<AActor*> Crates, Plates, Gates, Planks;
    TArray<UPrimitiveComponent*> PlankBodies;
};

/** Places Layout in World with Looks (one per ELook), every actor tagged Tag and Own; false with Why at the first actor
 *  that could not be placed (the caller takes the level back). */
bool PlaceLayout(UWorld& World, const FLayout& Layout, const TArray<UMaterialInterface*>& Looks, FName Own, FBuilt& Out, FString& Why);

/** The Play test's facts at Hold, read from Director's probe variables and the placed elements. */
TArray<FString> PlayFacts(const FSpec& Spec, const FPlan& Plan, const FLayout& Layout, const FString& Director, double Hold);
/** The compiled puzzle's Play test kept into Out when Payload asks (McpPuzzleFacts.cpp): characters of the Probe class
 *  spawned at the park points and launched in turn as the plan replays; one that would stop holding before the replay
 *  ends is not kept, and Out says why. */
void KeepPlayTest(FJsonObject& Out, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, const FPlan& Plan, const FLayout& Layout, const FString& Director,
                  const FString& Probe);

/** Where the compile keeps its assets, each checked before anything is written: the elements' materials in Folder,
 *  shared by the puzzles there (McpPuzzleAssets.cpp), and the director's probe character Blueprint, next to the
 *  director's (McpPuzzleProbe.cpp). */
struct FAssets
{
    FString Looks[LookCount];
    UMaterialInterface* Found[LookCount] = {};
    FString Probe;
    UBlueprint* ProbeFound = nullptr;
    UClass* ProbeParent = nullptr;
};
/** Whether PackagePath may hold the asset of Class the compile keeps there: room for a new one (Found null), or one of
 *  that class the caller may change (Found it); false with Why and Code otherwise, Change saying which input to change. */
bool PuzzleAssetSlot(const FString& PackagePath, const UClass& Class, const TCHAR* Change, UObject*& Found, FString& Why, FString& Code);
/** False with Why and Code when a material path cannot be used: outside the caller's paths, engine content, not a
 *  package name, or holding an asset of another kind. */
bool CheckAssets(const FString& Folder, FAssets& Out, FString& Why, FString& Code);
/** The probe of the director Blueprint at DirectorPath, <its package>_Probe: false with Why and Code when that path
 *  cannot be used (CheckAssets' reasons, or a Blueprint that is not a character's), when the probe there already serves
 *  a placed actor, a saved level or any asset but that director's (BLUEPRINT_IN_USE), or when the body's class no
 *  longer loads or derives from the probe. */
bool CheckProbe(const FSpec& Spec, UWorld& World, const FString& DirectorPath, FAssets& Out, FString& Why, FString& Code);
/** The materials, made and saved where missing (Saved lists each package written); false with Why and Code. */
bool MakeLooks(UEngineWireSubsystem& Bridge, const FString& RequestId, const FAssets& Assets, TArray<UMaterialInterface*>& Looks, TArray<FString>& Saved,
               FString& Why, FString& Code);

/** A probe as it stood before MakeProbe changed it (its parent class and its tuning), so a step of the compile that
 *  fails later can put it back: a refusal then leaves the puzzle in the level testing with the body it was compiled
 *  for. Nothing is held for a probe MakeProbe made, or left as it was. */
struct FProbeBefore
{
    TWeakObjectPtr<UBlueprint> Blueprint;
    TWeakObjectPtr<UClass> Parent;
    TArray<double> Tune;
    /** Puts the probe back and saves it; the sentence a refusal adds ("" when nothing was held). */
    FString PutBack();
};
/** The probe character class: Assets.Probe made, or kept, as a child of the body's class whose movement in the air is
 *  the model's (the heaviest gravity, the slowest run, the air control and falling braking proven with), and saved only
 *  where it differs; what it was is kept in Before. */
UClass* MakeProbe(const FSpec& Spec, UWorld& World, const FAssets& Assets, FProbeBefore& Before, TArray<FString>& Saved, FString& Why, FString& Code);
} // namespace McpPuzzle
