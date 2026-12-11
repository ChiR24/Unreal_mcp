// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Puzzle/McpPuzzle.h"

class AActor;
class UPrimitiveComponent;

// The puzzle in the level (McpPuzzleBuild.cpp) and its director Blueprint (McpPuzzleRecipe.cpp), plain engine nodes:
//   every tick, a plate is pressed while a crate (tagged CrateTag) rests on it; a gate stands shut, or sinks out of the
//   way while every plate of its own is pressed; a bridge's plank starts to simulate, falling about its hinge, once its
//   plate is pressed.
//   When the world holds probe characters (only a kept Play test brings them), the director also replays the plan: at
//   its time each shove sets the crate on its new spot, and each jump sets a probe on the takeoff point and launches it
//   at the proven speed; where each probe comes down is kept in PuzzleProbe<k>X/Y/Z for the test to judge.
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
    bool bMovesCrate = false; // a shove, or a step jump's crate set at the edge first
    FVector CrateFrom = FVector::ZeroVector, CrateTo = FVector::ZeroVector;
    int32 Probe = -1;
    FVector Takeoff = FVector::ZeroVector, Launch = FVector::ZeroVector;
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
    double SettleAt = 0.0; // game seconds by which every plank the replay drops has fallen to rest
};

TSharedPtr<FJsonObject> DirectorRecipe(const FDirectorData& D);

struct FBuilt
{
    TArray<AActor*> Crates, Plates, Gates, Planks;
    TArray<UPrimitiveComponent*> PlankBodies;
    FDirectorData Data;
    TArray<FBridgeFit> Fits;
    TArray<FVector> CrateStart;
};

/** Places the elements in the level (labels Prefix_<name>), each made a second time over the first. */
bool BuildLevel(UEngineWireSubsystem& Bridge, const FString& RequestId, UWorld& World, const FSpec& Spec, const FMoves& M, const FString& Prefix, const FString& Folder,
                FBuilt& Out, FString& Why, FString& Code);
/** The replay of Plan for a kept Play test: steps StepSeconds apart, the probes' park points, and when the planks it
 *  drops have fallen under WorldG (cm/s^2). */
void ReplayOf(const FSpec& Spec, const FMoves& M, const FPlan& Plan, const FBuilt& Built, double StepSeconds, double WorldG, FDirectorData& Data, TArray<FVector>& Parks);
/** The Play test's facts at Hold, read from Director's probe variables and the placed elements. */
TArray<FString> PlayFacts(const FSpec& Spec, const FPlan& Plan, const FBuilt& Built, const FString& Director, double Hold);
FVector CratePoint(const FSpec& Spec, int32 Crate, int32 Location, bool bPlate);
/** The probe character class (a child of the body's class, or of Character, falling as the heaviest body does), saved;
 *  null with Why and Code (PROBE_FAILED, SAVE_FAILED). */
UClass* ProbeClass(const FSpec& Spec, UWorld& World, const FString& Folder, FString& Why, FString& Code);
} // namespace McpPuzzle
