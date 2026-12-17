// Copyright (c) 2025 EngineWire Contributors
#pragma once

// compile_rig_profile beyond the pruning: the proof that the cooked state restores what RigLogic builds from the DNA,
// and the final step that writes the profile's outputs together.

#include "Rig/McpRigSource.h"

#if MCP_HAS_RIGLOGIC
struct FRigLogicConfiguration;
class USkeletalMesh;

namespace McpRig
{
/** The cooked runtime against the DNA one. bUseOptimizedCooking stores RigLogic's dumped state and loads it with
 *  FRigLogic(FArchive*); RigLogicLib's Configuration serializer writes every field but floatingPointType, so the state
 *  always comes back with the library default, half floats, whatever precision the rig was built at (Auto resolves to
 *  full floats on this platform). The proof therefore has two parts: the restored rig must evaluate exactly as RigLogic
 *  built from the DNA at the precision it restores to (the dump itself loses nothing), and the precision it loses
 *  against the rig as built (what the editor evaluates) is measured as movement, with the pruning's own error model:
 *  per joint |dt| + reach x (the angle between the rotations + |ds|), summed along each root-to-joint chain, against
 *  each LOD's tolerance. Both initialisations are timed, best of Runs. */
struct FCookProof
{
	double FromDnaMicros = 0.0, FromStateMicros = 0.0, ExactGap = 0.0;
	TArray<double> LodMoved;
	int32 StateBytes = 0, Samples = 0;
	bool bRestored = false;
	FString BuiltPrecision, RestoredPrecision;
};

FCookProof ProveCooking(const TSharedPtr<IDNAReader>& Reader, const FRigLogicConfiguration& Config, const FBehavior& Rig, const TArray<double>& Reaches, int32 Runs, int32 Seed);

/** What the final step writes: the DNA asset at AssetPath, the .dna file at FileAbs (FilePath as the caller gave it,
 *  for messages) and the skeletal mesh already built in the editor (null when none was asked), made there by this call
 *  when bMeshIsNew. */
struct FProfileOutputs
{
	FString AssetPath, FileAbs, FilePath;
	USkeletalMesh* Mesh = nullptr;
	bool bMeshIsNew = false;
};

/** Refuses a DNA asset at AssetPath that this step could not put back on a failure: another kind of asset (ASSET_EXISTS),
 *  or a DNA asset holding no DNA data, which UDNA has no way to return to. True when the path is free or holds a DNA
 *  asset with data. Asked before anything is built. */
bool CanReplaceDnaAsset(const FString& AssetPath, FString& Code, FString& Why);

/** The outputs written as one step: the .dna file, then the DNA asset (made, or replaced in place) with the pruned
 *  reader and bUseOptimizedCooking, saved, then the mesh saved. When a step fails, what the earlier ones wrote is put
 *  back (the file's old bytes, or the file removed; the asset's old reader, config and cooking flag, saved again, or
 *  the new asset deleted) and a mesh made by this call is deleted; null then, with Code and Why. bOutReplaced: the
 *  asset held DNA before. */
UDNA* WriteProfileOutputs(const FProfileOutputs& Outputs, const TSharedPtr<IDNAReader>& Written, const TArray<uint8>& Bytes, bool& bOutReplaced, FString& Code, FString& Why);
} // namespace McpRig
#endif
