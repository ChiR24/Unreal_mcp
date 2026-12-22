// Copyright (c) 2025 EngineWire Contributors
#pragma once

// What a compile read or wrote, kept as it was when its work began, so the game thread can tell before it publishes
// the work's result whether that asset was edited meanwhile (an editor user, another call): a result proved against one
// version of a mesh is never published for another.

#include "CoreMinimal.h"
#include "Hash/CityHash.h"
#include "McpSpatialCore.h"

namespace McpCharRevision
{
template <typename T>
uint64 HashOf(const TArray<T>& Values, uint64 Seed)
{
	return CityHash128to64({Seed, CityHash64(reinterpret_cast<const char*>(Values.GetData()), uint32(Values.Num()) * sizeof(T))});
}

/** A fingerprint of everything a mesh carries: positions, triangles, corner attributes and groups, with their counts. */
inline uint64 Fingerprint(const McpSpatial::FMesh& M)
{
	uint64 H = CityHash128to64({uint64(M.Positions.Num()), (uint64(uint32(M.Indices.Num())) << 32) | uint32(M.NumCornerProps)});
	H = HashOf(M.Positions, H);
	H = HashOf(M.Indices, H);
	H = HashOf(M.CornerProps, H);
	H = HashOf(M.TriGroups, H);
	return CityHash128to64({H, uint64(int64(M.NormalProp))});
}

/** Whether A and B are the same mesh, value for value. */
inline bool Same(const McpSpatial::FMesh& A, const McpSpatial::FMesh& B)
{
	return A.NumCornerProps == B.NumCornerProps && A.NormalProp == B.NormalProp && A.Positions == B.Positions && A.Indices == B.Indices && A.CornerProps == B.CornerProps
		&& A.TriGroups == B.TriGroups;
}

/** The refusal of a result whose asset changed while the work ran (ASSET_CHANGED). */
inline FString Changed(const FString& Path, const TCHAR* While, const TCHAR* Kept)
{
	return FString::Printf(TEXT("%s changed while %s (it was edited, renamed or replaced), so the result was proved against a version that is gone. %s Run it again."), *Path, While, Kept);
}
} // namespace McpCharRevision
