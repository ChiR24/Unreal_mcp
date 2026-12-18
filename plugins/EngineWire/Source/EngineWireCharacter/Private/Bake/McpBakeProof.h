// Copyright (c) 2025 EngineWire Contributors
#pragma once

// bake_mesh_maps' repack of the low mesh and the checks on what was baked and stored.

#include "Bake/McpBakeRequest.h"

namespace McpBake
{
/** The low mesh with its UV0 charts texel-equalized and packed onto at most Tiles UDIM tiles, written to AssetPath;
 *  Report gets charts, tilesUsed, texelsPerCm, densityCvBefore/After. The plan is made first and Admit asked with the
 *  tiles it uses before anything is written (false refuses with its Code and Why). Null (Code, Why) when it cannot. */
UStaticMesh* Repack(UStaticMesh* Low, int32 Tiles, int32 Resolution, int32 Padding, const FString& AssetPath, TFunctionRef<bool(int32 TilesUsed, FString& Code, FString& Why)> Admit,
	const TSharedPtr<FJsonObject>& Report, FString& Code, FString& Why);

/** The rules on the bake, from the low mesh and what the stream gathered: texel_density (charts at one density, when
 *  repacked), no_overlap (no texel in two charts), coverage (rays that found the high), normal_decode (the encoded
 *  normal map, decoded in the engine's frame, gives the high's normal), height_decode (the encoded height gives the
 *  baked one). Runs off the game thread; once Stop is set it ends at the next tile or row (its caller drops it). */
TSharedPtr<FJsonObject> Prove(const FLow& Low, const FBakeStream& Stream, bool bRepacked, double MinCoverage, double MaxNormalDegrees, const TSharedPtr<FJsonObject>& Report,
	int32& OutFailed, const std::atomic<bool>* Stop = nullptr);
/** The stored rule: Textures textures written, each read back with a block per tile holding the bytes encoded (a write
 *  that does not stops with WRITE_FAILED before this), and none missing. */
void ProveStored(const TSharedPtr<FJsonObject>& Rules, int32 Textures, int32 Tiles, int32& InOutFailed);
} // namespace McpBake
