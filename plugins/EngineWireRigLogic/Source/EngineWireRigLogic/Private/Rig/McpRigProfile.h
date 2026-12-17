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
 *  for messages; never the source DNA file SourceFile) and the skeletal mesh already built in the editor (null when
 *  none was asked), with every package its build made or changed (MeshPackages, the mesh's own first: its skeleton, the
 *  DNA asset it carries), and of those the ones in the editor before the build (LoadedBefore: never removed). */
struct FProfileOutputs
{
	FString AssetPath, FileAbs, FilePath, SourceFile;
	USkeletalMesh* Mesh = nullptr;
	TArray<FString> MeshPackages;
	TSet<FString> LoadedBefore;
};

/** Refuses a DNA asset at AssetPath that this step could not put back on a failure: another kind of asset (ASSET_EXISTS),
 *  or a DNA asset holding no DNA data, which UDNA has no way to return to. True when the path is free or holds a DNA
 *  asset with data. Asked before anything is built. */
bool CanReplaceDnaAsset(const FString& AssetPath, FString& Code, FString& Why);

/** Refuses (UNSAVED_CHANGES) a skeletal mesh at MeshPath that a failure could not give back: one whose package, its
 *  skeleton's or its DNA asset's has unsaved changes, since a failed compile reads the mesh back from disk. Asked
 *  before anything is built. */
bool CanRebuildMesh(const FString& MeshPath, FString& Code, FString& Why);

/** True when A and B are one file on disk: the same path, or a hard or symbolic link to the other. */
bool SameFileOnDisk(const FString& A, const FString& B);

/** The content packages with unsaved changes, by name. */
TSet<FString> DirtyPackageNames();

/** The project's packages in the editor now, by name. */
TSet<FString> LoadedPackageNames();

/** The project's packages changed since Before (dirty now, not then), First (the mesh's) leading when it exists. */
TArray<FString> PackagesChangedSince(const TSet<FString>& Before, const FString& First);

/** Packages a failed build or write changed, put back: those with a saved file (Saved) read back from disk; those made
 *  by this call let go from the editor without touching a file by the package's name, their saved file removed first
 *  through RemoveMadeFile (only while it is the one this call saved); one in the editor before the call (LoadedBefore)
 *  with no saved file is never removed, and is named as left as the build changed it. Names what could not be put back,
 *  or empty. */
FString PutBackPackages(const TArray<FString>& Names, const TSet<FString>& Saved, const TSet<FString>& LoadedBefore, TFunctionRef<bool(const FString&, FString&)> RemoveMadeFile);

/** The outputs written as one step: the .dna file (through the project-file writer, refused INVALID_ARGUMENT when it is
 *  the source DNA file by now), then the DNA asset (made, or replaced in place) with the pruned
 *  reader and bUseOptimizedCooking, saved, then the mesh's packages saved. Each is kept as it is on disk first. When a
 *  step fails, what the earlier ones wrote is put back from what was kept: the file's old bytes (or the file removed),
 *  the asset's old reader, config and cooking flag in the editor and its old file on disk (or the new asset let go and its file removed),
 *  the mesh's packages read back from disk (or let go and their files removed when new), only where the file there is
 *  the one this call left; each is read again, and Why names any that could not
 *  be put back. Null then, with Code. bOutReplaced: the asset held DNA before. */
UDNA* WriteProfileOutputs(const FProfileOutputs& Outputs, const TSharedPtr<IDNAReader>& Written, const TArray<uint8>& Bytes, bool& bOutReplaced, FString& Code, FString& Why);
} // namespace McpRig
#endif
