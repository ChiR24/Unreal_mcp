// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Puzzle/McpPuzzlePlan.h"

class AActor;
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

/** Where the compile keeps its assets, each checked before anything is written (McpPuzzleAssets.cpp): the elements'
 *  materials in Folder, shared by the puzzles there, and the puzzle's own probe character Blueprint. */
struct FAssets
{
    FString Looks[LookCount];
    UMaterialInterface* Found[LookCount] = {};
    FString Probe;
    UBlueprint* ProbeFound = nullptr;
    UClass* ProbeParent = nullptr;
};
/** False with Why and Code when an asset path cannot be used: outside the caller's paths, engine content, not a package
 *  name, or holding an asset of another kind; or the body's class no longer loads. */
bool CheckAssets(const FSpec& Spec, const FString& Folder, const FString& Prefix, FAssets& Out, FString& Why, FString& Code);
/** The materials, made and saved where missing (Saved lists each package written); false with Why and Code. */
bool MakeLooks(UEngineWireSubsystem& Bridge, const FString& RequestId, const FAssets& Assets, TArray<UMaterialInterface*>& Looks, TArray<FString>& Saved,
               FString& Why, FString& Code);
/** The probe character class: Assets.Probe made, or kept, as a child of the body's class whose movement in the air is the
 *  model's (the heaviest gravity, the slowest run, the air control and falling braking proven with), saved. */
UClass* MakeProbe(const FSpec& Spec, UWorld& World, const FAssets& Assets, TArray<FString>& Saved, FString& Why, FString& Code);
} // namespace McpPuzzle
