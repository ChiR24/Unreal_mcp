// Copyright (c) 2025 EngineWire Contributors
#pragma once

// compile_rig_profile beyond the pruning: the proof that the cooked state restores what RigLogic builds from the DNA,
// and the final step that writes the profile's outputs together.

#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Misc/SecureHash.h"
#include "Rig/McpRigSource.h"

#if MCP_HAS_RIGLOGIC
struct FRigLogicConfiguration;
class UPackage;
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

/** A file as read at one moment, through one open: whether one was there, the SHA-1 of its bytes, and which file it was
 *  (Stamp: the project-file writer's, unset for bytes alone). bUnread: a file was there that could not be read; such a
 *  state equals none. States are equal by bytes; a put-back or removal is made only while the file there is Stamp,
 *  compared where no other writer reaches it (McpReplaceProjectFile, McpRemoveProjectFile). */
struct FFileState
{
	bool bThere = false, bUnread = false;
	FSHAHash Hash;
	FMcpProjectFileStamp Stamp;
	bool operator==(const FFileState& Other) const { return !bUnread && !Other.bUnread && bThere == Other.bThere && (!bThere || Hash == Other.Hash); }
};

/** The state of Bytes as a file (no stamp). */
FFileState FileStateOf(TArrayView<const uint8> Bytes);

/** The state of the file at Path now, read through the project-file writer (none there: bThere false), its bytes in
 *  OutBytes when given; bUnread with why in OutWhy when a file there cannot be read whole and steady. */
FFileState FileStateAt(const FString& Path, TArray<uint8>* OutBytes = nullptr, FString* OutWhy = nullptr);

/** The state of the file a write left, from the stamp the writer gave it (none: an unset stamp). */
FFileState FileStateWritten(const FMcpProjectFileStamp& Stamp);

/** An output's file as it was before a step wrote it (its bytes and state), and as the step left it (Written: the file
 *  this call wrote, or the file a save is shown to have written; none when the step wrote nothing). Only a file still
 *  as this call left it is ever put back or removed, so another writer's file or update stays. */
struct FKeptFile
{
	FString Path;
	bool bHad = false;
	TArray<uint8> Bytes;
	FFileState Kept, Written, BeforeSave;
	bool bUnsure = false;   // a save failed and the file changed meanwhile: whether it holds this call's bytes is not known
	bool bUnproved = false; // a save succeeded, but the file there now cannot be shown to be the one it wrote
	/** Before a save the engine writes (its own file moved into place): false when the file there is no longer Was
	 *  (none there both times counts as the same), so the save never displaces an update another writer made since the
	 *  file was kept (one made between this check and the engine's own move into place is not seen). */
	bool Saving(const FFileState& Was);
	/** After that save: whether it wrote, and what (a package file is this call's only when the hash the save gave the
	 *  package is the one in the file's header, read through the open its stamp is taken from). */
	void Saved(bool bOk, const UPackage* Package);
};

/** The file at Path kept as it is (none there is kept as none). False, OutWhy saying so, when a file there cannot be read. */
bool KeepFile(const FString& Path, FKeptFile& Out, FString& OutWhy);

/** The file put back as it was and read again: true when it now is, or when this call left nothing there. Where there
 *  was none, the file this call made is removed. Either is done only while the file there is still the one this call
 *  wrote, compared and changed as one step through the project-file writer: another writer's file or update stays, and
 *  OutWhy says so. */
bool PutBackFile(const FKeptFile& Kept, FString& OutWhy);

/** True when A and B are one file on disk: the same path, or a hard or symbolic link to the other. */
bool SameFileOnDisk(const FString& A, const FString& B);

/** The content packages with unsaved changes, by name. */
TSet<FString> DirtyPackageNames();

/** The project's packages in the editor now, by name. */
TSet<FString> LoadedPackageNames();

/** The project's packages changed since Before (dirty now, not then), First (the mesh's) leading when it exists. */
TArray<FString> PackagesChangedSince(const TSet<FString>& Before, const FString& First);

/** Packages a failed build or write changed, put back: those with a saved file (Saved) read back from disk; those made
 *  by this call let go from the editor, a file it saved for them removed first while it is still that file (MadeFile:
 *  false, with why, when it could not be); one in the editor before the call (LoadedBefore) with no saved file is never
 *  removed, and is named as left as the build changed it. Names what could not be put back, or empty. */
FString PutBackPackages(const TArray<FString>& Names, const TSet<FString>& Saved, const TSet<FString>& LoadedBefore, TFunctionRef<bool(const FString&, FString&)> MadeFile);

/** The outputs written as one step: the .dna file (through the project-file writer, only over the file kept, refused
 *  INVALID_ARGUMENT when it is the source DNA file by now), then the DNA asset (made, or replaced in place) with the
 *  pruned reader and bUseOptimizedCooking, saved, then the mesh's packages saved. Each is kept as it is on disk first.
 *  When a step fails, what the earlier ones wrote is put back from what was kept (PutBackFile): the file's old bytes, the
 *  asset's old reader, config and cooking flag in the editor and its old file on disk (a new asset let go from the
 *  editor), the mesh's packages read back from disk (new ones let go), only where the file there is the one this call
 *  left; each is read again. A file this call made is removed while it is still that file. Why names all that could not
 *  be put back. Null then, with Code. bOutReplaced: the asset held DNA before. */
UDNA* WriteProfileOutputs(const FProfileOutputs& Outputs, const TSharedPtr<IDNAReader>& Written, const TArray<uint8>& Bytes, bool& bOutReplaced, FString& Code, FString& Why);
} // namespace McpRig
#endif
