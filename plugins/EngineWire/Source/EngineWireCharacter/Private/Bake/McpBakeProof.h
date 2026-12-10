// Copyright (c) 2025 EngineWire Contributors
#pragma once

// bake_mesh_maps' repack of the low mesh and the checks on what was baked and stored.

#include "Bake/McpBakeRequest.h"

namespace McpBake
{
/** The low mesh with its UV0 charts texel-equalized and packed onto Tiles UDIM tiles, written to AssetPath; Report
 *  gets charts, tilesUsed, texelsPerCm, densityCvBefore/After. Null (Code, Why) when it cannot. */
UStaticMesh* Repack(UStaticMesh* Low, int32 Tiles, int32 Resolution, int32 Padding, const FString& AssetPath, const TSharedPtr<FJsonObject>& Report, FString& Code, FString& Why);

/** The rules on the bake: texel_density (charts at one density, when repacked), no_overlap (no texel in two charts),
 *  coverage (rays that found the high), normal_decode (the stored normal map, decoded in the engine's frame, gives
 *  the high's normal), height_decode (the stored height gives the baked one), stored (a block per tile). Stored is
 *  per map in the order Normal, AO, Curvature, BentNormal, Height, ID. */
TSharedPtr<FJsonObject> Prove(const FLow& Low, const TArray<FTileMaps>& Maps, const TArray<TArray<FBakeImage>>& Stored, bool bRepacked, double HeightRange, double MinCoverage,
	double MaxNormalDegrees, const TSharedPtr<FJsonObject>& Report, int32& OutFailed);
} // namespace McpBake
