// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Where a MetaHuman rig action's DNA comes from, and the meshes it carries.

#include "Rig/McpRigDna.h"

#if MCP_HAS_RIGLOGIC
class FJsonObject;
class UDNA;

namespace McpRig
{
struct FSource
{
	TSharedPtr<IDNAReader> Reader;
	/** A short name for outputs (the file or asset name). */
	FString Name;
	/** What was read: the file or asset path. */
	FString Origin;
	/** The DNA asset read (dnaAssetPath), or null. */
	UDNA* Asset = nullptr;
	/** The .dna file read (archetype or dnaPath), absolute, or empty. */
	FString File;
};

/** archetype (face, body or combined: the MetaHuman archetype DNA the engine ships), dnaPath (a .dna file in the
 *  project) or dnaAssetPath (a DNA asset); exactly one. */
bool ResolveSource(const TSharedPtr<FJsonObject>& Payload, FSource& Out, FString& Code, FString& Why);

struct FGeometry
{
	TArray<FMesh> Meshes;
	/** Per LOD: its meshes (indices into Meshes) and the joints that skin them. */
	TArray<TArray<int32>> LodMeshes;
	TArray<TSet<uint16>> Skinning;
};

/** The DNA's meshes (none for a behaviour-only DNA), blend shape targets when asked. */
void ReadGeometry(const IDNAReader& Reader, bool bBlendShapes, FGeometry& Out);
} // namespace McpRig
#endif
