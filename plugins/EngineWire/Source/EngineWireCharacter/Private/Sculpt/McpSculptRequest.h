// Copyright (c) 2025 EngineWire Contributors
#pragma once

// compile_sculpt's request: the strokes as the payload gives them, and the rules its answer proves.

#include "Sculpt/McpSculpt.h"

class FJsonValue;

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
 *  then each paint stroke in order gives its material to the triangles whose centre lies inside it. OutReached holds,
 *  per stroke, the triangles inside it, OutPainted those it still holds after the later paint strokes (both 0 for any
 *  other stroke). */
void AssignGroups(McpSpatial::FMesh& Mesh, const McpSpatial::FMesh* Source, TArrayView<const FStrokeSpec> Strokes, TArray<int32>& OutPainted, TArray<int32>& OutReached);

/** The sculpt's checks on the smoothed mesh: manifold (closed, oriented, no crossing faces), field (every vertex within
 *  Tolerance of the sculpted field's zero set), volume (Taubin's change within MaxVolumeChange of the extraction's
 *  volume), strokes (each added chain's points solid, each carved one's empty, where the voxels resolve its radius). */
TSharedPtr<FJsonObject> Prove(const McpSpatial::FMesh& Smoothed, const FGrid& Grid, TArrayView<const FStrokeSpec> Strokes, double Tolerance, double RawVolume, double MaxVolumeChange,
	int32& OutFailed);
} // namespace McpSculpt
