// Copyright (c) 2025 EngineWire Contributors
// ArchViz views (build_environment compile_archviz_views, audit_archviz_views): presentation cameras for rooms, placed
// by coverage and judged by the conventions of architectural photography. Each room's floor and walls are sampled; a
// camera at eye height on a grid inside the room sees the samples in its frustum that a trace reaches. The views are
// laid by the layout engine: maximum coverage with no near-duplicate shots solved exactly by CP-SAT over the grid's
// spots and 16 headings (McpArchVizSelect.cpp), then each pose annealed off the grid against traced coverage
// (McpArchVizAnneal.cpp). Every camera is
// level (two-point perspective: verticals stay vertical), clear of the walls, on a moderate lens, focused on what it
// faces, and on one manual exposure, so a series of renders matches.
#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "Domains/Environment/Interiors/McpInterior.h"

class AActor;
class ACineCameraActor;
class ADirectionalLight;
class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

namespace McpArchViz {
// The tag every camera compile_archviz_views places carries.
extern const FName ArchVizTag;

struct FLens {
  double HFovDeg = 75.0;
  double Aspect = 16.0 / 9.0;
  double SensorWidthMm = 36.0;
  double FocalMm() const;
  double VFovDeg() const;
};

// ---- Pure ----

// Whether P is in the frustum of a level camera at Cam facing YawDeg, at least MinDistance away.
bool InFrustum(const FVector &Cam, double YawDeg, const FLens &Lens, const FVector &P, double MinDistance);
// Points on the room's floor and walls every SpacingCm, each held Inset off its surface into the room.
TArray<FVector> Samples(const McpInterior::FRoom &Room, double SpacingCm, double InsetCm = 5.0);
// Camera spots on a GridCm grid at least ClearanceCm inside the walls, at EyeCm above the floor.
TArray<FVector> Spots(const McpInterior::FRoom &Room, double GridCm, double ClearanceCm, double EyeCm);
// Greedy maximum coverage: up to MaxPicks of the sets, each the one adding most members not yet covered, stopping when
// none adds MinGain; a pick bars the sets Conflicts lists for it.
TArray<int32> Greedy(const TArray<TBitArray<>> &Sets, int32 MaxPicks, int32 MinGain, const TArray<TArray<int32>> *Conflicts = nullptr);

// A view's pose: a level camera at Eye facing Yaw degrees.
struct FPose {
  FVector Eye = FVector::ZeroVector;
  double Yaw = 0.0;
};
// For each pose, the others too alike to show beside it: within SeparationCm and facing within SeparationDeg.
TArray<TArray<int32>> Conflicts(const TArray<FPose> &Poses, double SeparationCm, double SeparationDeg);
struct FPicks {
  TArray<int32> Views; // in the order each adds most
  int32 Covered = 0, GreedyCovered = 0;
  double Objective = 0.0, Bound = 0.0, Seconds = 0.0;
  bool bOptimal = false;
  FString Solver, Why; // cp-sat, or greedy with why
};
// The layout engine's discrete stage: the views covering most samples, at most MaxViews, each adding at least MinGain, none in conflict.
FPicks PickViews(const TArray<TBitArray<>> &Sets, const TArray<TArray<int32>> &Conflict, int32 MaxViews, int32 MinGain, double Seconds);
// The shutter time, seconds, giving EV100 at f-number FStop and ISO; and the EV100 of a setting.
double ShutterFor(double Ev100, double FStop, double Iso);
double Ev100Of(double ShutterSeconds, double FStop, double Iso);

// ---- Editor ----

// Whether a trace from Eye reaches Point (no blocking hit before it, within 10 cm), Ignore excepted.
bool Sees(UWorld &World, const FVector &Eye, const FVector &Point, const TArray<AActor *> &Ignore);

// Where a camera may stand: nothing within ClearanceCm around the eye, and open floor (not a table) EyeMin..EyeMax below.
struct FStand {
  double ClearanceCm = 40.0, EyeMinCm = 110.0, EyeMaxCm = 180.0;
  bool Clear(UWorld &World, const FVector &Eye, const TArray<AActor *> &Ignore) const;
};
// The samples a pose frames that a trace reaches, as a set over Points.
TBitArray<> Framed(UWorld &World, const FPose &Pose, const FLens &Lens, const TArray<FVector> &Points, const TArray<AActor *> &Ignore);
struct FAnnealed {
  int32 Before = 0, After = 0, Steps = 0, Accepted = 0;
};
// The layout engine's continuous stage: simulated annealing of the picked poses off the grid. A step moves one view up to half a grid
// cell and turns it up to half a heading, both shrinking as the temperature falls (geometric, from MinGain samples to a
// hundredth of it); the step stands if the views together frame more, or by the Metropolis rule; a pose that is not
// clear, leaves the room's spots, frames under Least samples alone or comes too alike to another is never taken. The
// best set seen is kept, so the union never falls below the solver's.
FAnnealed Anneal(UWorld &World, const McpInterior::FRoom &Room, const FStand &Stand, const FLens &Lens, const TArray<FVector> &Points,
                 const TArray<AActor *> &Ignore, double GridCm, int32 Least, int32 MinGain, double SeparationCm, double SeparationDeg, int32 Steps,
                 int32 Seed, TArray<FPose> &InOutPoses, TArray<TBitArray<>> &InOutSets);

// The directional light sun.sunActor names (default the first), with where the sun stands at sun.hour of sun.dayOfYear at
// sun.latitude; null, with why, when there is none or the sun is down.
ADirectionalLight *SunFor(UWorld &World, const TSharedPtr<FJsonObject> &Sun, double &OutElevationDeg, double &OutAzimuthDeg, FString &OutWhy,
                          FString &OutCode);
// The series' camera: the lens's sensor and focal length, manual focus at FocusCm, fstop and iso on the manual exposure of
// ev100 (the payload's, defaults 8, 100, 7).
void SetLens(ACineCameraActor &Camera, const FLens &Lens, double FocusCm, const TSharedPtr<FJsonObject> &Payload);

// The rooms of a request: rooms[] entries, each as compile_interior reads one ({room:{min,max}} or {roomActor}), with
// a name (default Room<N>).
bool ReadRooms(UWorld *World, const TSharedPtr<FJsonObject> &Payload, TArray<McpInterior::FRoom> &Rooms,
               TArray<FString> &Names, FString &OutWhy);

// audit_archviz_views on the cameras named (default those tagged mcp.archviz), rooms optional.
TSharedPtr<FJsonObject> Audit(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FString &OutError);

bool HandleCompileArchVizViews(UEngineWireSubsystem *Bridge, const FString &RequestId,
                               const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAuditArchVizViews(UEngineWireSubsystem *Bridge, const FString &RequestId,
                             const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpArchViz
