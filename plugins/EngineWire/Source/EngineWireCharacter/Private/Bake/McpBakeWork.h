// Copyright (c) 2025 EngineWire Contributors
#pragma once

// bake_mesh_maps' run: what the game thread read for the bake, what the worker baked from it, and the answer the game
// thread writes and sends.

#include "Bake/McpBakeProof.h"
#include "McpCharWork.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FMcpBridgeWebSocket;
class UStaticMesh;
class UEngineWireSubsystem;

namespace McpBake
{
struct FBakeWork
{
	FLow Low;
	McpSpatial::FMesh HighMesh;
	FOptions Options;
	int32 Tiles = 1;
	bool bRepacked = false;
	double MinCoverage = 0.99, MaxNormalDegrees = 2.0;
	FString Folder, Base, HighName, HighPath, LowName, LowPath;
	// The two meshes as the bake read them, for the game thread to see before it publishes whether either was edited
	// while the bake ran: the low mesh by its copy (Low), the high one by its fingerprint (the worker drops its copy).
	TWeakObjectPtr<UStaticMesh> LowAsset, HighAsset;
	uint64 HighFingerprint = 0;
	int64 HighReadBytes = 0; // what reading the high mesh holds (MeshReadBytes: its triangles and UV layers), to see a larger one before it is read again
	TSharedPtr<FJsonObject> Result;
	double Start = 0.0;
	// The bake's part of the memory the compiles share, from before its inputs are read until it has answered.
	McpCharWork::FHoldRef Hold = MakeShared<McpCharWork::FHold, ESPMode::ThreadSafe>();
	// Filled by the worker.
	FBakeStream Stream;
	TSharedPtr<FJsonObject> Rules;
	int32 Failed = 0, HighTriangles = 0;
	bool bDone = false;
};
using FBakeWorkRef = TSharedRef<FBakeWork, ESPMode::ThreadSafe>;

/** Worker thread: the high mesh's BVH, the bake tile by tile and its proof; false once the run is stopped. */
bool RunBake(FBakeWork& W, const McpCharWork::FRun& Run);
/** Game thread, after the bake: the textures written and read back, and the answer. */
void AnswerBake(UEngineWireSubsystem& Self, const FBakeWorkRef& W, const McpCharWork::FRun& Run, const TSharedPtr<FMcpBridgeWebSocket>& Socket);
} // namespace McpBake
