// Copyright (c) 2025 EngineWire Contributors
#pragma once

// compile_sculpt's request: the strokes as the payload gives them, and the rules its answer proves.

#include "McpCharWork.h"
#include "Sculpt/McpSculpt.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FJsonValue;
class UMaterialInterface;

namespace McpSculpt
{
/** A stroke and the material slot its added surface takes (-1: the nearest source triangle's). */
struct FStrokeSpec
{
	FStroke Stroke;
	int32 Material = -1;
};

/** {x, y, z} or [x, y, z]. */
bool ReadPoint(const TSharedPtr<FJsonValue>& V, FVector3d& Out);
/** The payload's strokes (none: an empty list). */
bool ReadStrokes(const TSharedPtr<FJsonObject>& Payload, TArray<FStrokeSpec>& Out, FString& Why);

/** Each triangle's material: the nearest source triangle's group, or a material stroke's where its surface is nearer;
 *  then each paint stroke in order gives its material to what lies inside it. A triangle with corners of two materials is
 *  cut where they meet, its surface staying as it is. OutReached holds, per stroke, the triangles inside it, OutPainted
 *  those it still holds after the later paint strokes (both 0 for any other stroke). Once Stop is set the rest are left
 *  out (the caller discards the mesh). */
void AssignGroups(McpSpatial::FMesh& Mesh, const McpSpatial::FMesh* Source, TArrayView<const FStrokeSpec> Strokes, TArray<int32>& OutPainted, TArray<int32>& OutReached,
	const std::atomic<bool>* Stop = nullptr);

/** The sculpt's checks on the smoothed mesh: manifold (closed, oriented, no crossing faces), field (every vertex within
 *  Tolerance of the sculpted field's zero set), volume (Taubin's change within MaxVolumeChange of the extraction's
 *  volume), strokes (each added chain's points solid, each carved one's empty, where the voxels resolve its radius).
 *  Once Stop is set no further check starts (the caller discards what it holds). */
TSharedPtr<FJsonObject> Prove(const McpSpatial::FMesh& Smoothed, const FGrid& Grid, TArrayView<const FStrokeSpec> Strokes, double Tolerance, double RawVolume, double MaxVolumeChange,
	int32& OutFailed, const std::atomic<bool>* Stop = nullptr);

/** One compile_sculpt, carried between its steps: what the game thread read, then what the worker made of it. Holds no
 *  object: the source's materials are held by the game thread's part alone (it may outlive the worker's). */
struct FSculptWork
{
	TArray<FStrokeSpec> Strokes;
	McpSpatial::FMesh Source;
	FString AssetPath, SourcePackage, Collision;
	TArray<FString> MaterialPaths; // by slot, instead of the source's
	TWeakObjectPtr<UObject> SourceAsset; // the source mesh, wherever it is renamed to meanwhile (game thread only)
	FBox3d Box = FBox3d(ForceInit);
	double Voxel = 1.0, Band = 1.0, Lambda = 0.5, Mu = 0.0, Tolerance = 1.0, MaxVolumeChange = 0.01;
	int32 Pad = 0, Iterations = 10;
	FGrid Grid;
	int64 Inside = 0;
	McpSpatial::FMesh Mesh;
	double RawVolume = 0.0, LaplacianVolume = 0.0, FinalVolume = 0.0;
	int32 Unsmoothed = 0, Failed = 0, Paints = 0;
	TArray<int32> Painted, Reached;
	TSharedPtr<FJsonObject> Rules;
	FString Why, Code;
	bool bOk = false;
	// The sculpt's part of the memory the compiles share, from before its source is read until it has answered: what it
	// holds before its surface (the source, its winding tree and the grid), and then that surface too.
	McpCharWork::FHoldRef Hold = MakeShared<McpCharWork::FHold, ESPMode::ThreadSafe>();
	int64 HeldBeforeSurface = 0;
};

/** The sculpt off the game thread: the field, the strokes, the extraction, the smoothing and the proof, the grid freed
 *  once proved. False with Why and Code: EMPTY_RESULT, NON_FINITE_RESULT, SURFACE_TOO_LARGE or MEMORY_BUSY (the surface
 *  counted before it is built), or CANCELLED once the run is stopped. */
bool RunSculpt(FSculptWork& Work, const McpCharWork::FRun& Run);
} // namespace McpSculpt
