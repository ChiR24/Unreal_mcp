// Copyright (c) 2025 EngineWire Contributors
#pragma once

// compile_rig_profile's outputs recorded on disk as its final step writes them (Saved/EngineWire/RigCompiles/<id>/):
// for each output file, a copy of its bytes as kept, the file this call left there (its stamp) and whether a write of it
// is under way (with the stamp of the file it is about to put there, where the writer tells it). The folder is this
// user's alone, as the copies are of files others may not be let read. A compile the editor did not finish (it closed or stopped between two of its writes) is put back at the
// editor's next start as a failed one is (PutBackFile): each file only while it is still the one this call left, the
// latest written first. What cannot be is named in the log, its copy kept beside the record with a note of whose it is.
// The editor holds its record while the compile runs, so another one that starts on the project (a second editor, a
// commandlet) leaves a compile under way alone.

#include "Rig/McpRigProfile.h"

#if MCP_HAS_RIGLOGIC
namespace McpRig
{
/** One record held by the editor whose compile it is: the file "held" in its folder, locked until it is let go or the
 *  editor stops, however it stops (the system lets go of it then). */
class FRecordHold
{
public:
	FRecordHold() = default;
	FRecordHold(const FRecordHold&) = delete;
	FRecordHold& operator=(const FRecordHold&) = delete;
	/** Held now: false where another editor holds it, or the file system has no lock to tell by. */
	bool Take(const FString& Folder);
	void LetGo();
	~FRecordHold() { LetGo(); }

private:
	FString File;
	UPTRINT Handle = 0; // the open file (a Windows handle, or a descriptor counted from 1); 0: none
};

class FCompileRecord
{
public:
	/** Begun for Files, each kept and none written yet: held, their copies, then the record. False, OutWhy saying why. */
	bool Begin(const TArray<const FKeptFile*>& InFiles, FString& OutWhy);
	/** The record written again as File now stands: bUnderWay while a write or save of it is under way (its file
	 *  before it in BeforeSave; Staged: the file it is about to put there, where the writer tells it), else what it
	 *  wrote. False, OutWhy saying why: the step must not go on unrecorded. */
	bool Note(const FKeptFile& File, bool bUnderWay, FString& OutWhy, const FMcpProjectFileStamp& Staged = FMcpProjectFileStamp());
	/** Removed: the compile finished, or its failure was put back. */
	void End();
	/** Kept for recovery by hand instead (Left: what could not be put back, and why): the copies stay with a note of
	 *  whose each is, the record goes so no start acts on it (it stays when that note cannot be written: it alone says
	 *  whose they are). Returns the folder, or empty when nothing was copied. */
	FString Keep(const TArray<FString>& Left);
	~FCompileRecord() { End(); }

private:
	FString Folder;
	FRecordHold Hold;
	TArray<const FKeptFile*> Files;
	TMap<const FKeptFile*, int32> Order; // when each file was last noted, so the latest write is put back first
	TMap<const FKeptFile*, FMcpProjectFileStamp> UnderWay; // each write under way, with the file it is about to put there
	int32 Next = 0;
	bool Write(FString& OutWhy) const;
};

/** Every compile an editor that stopped left recorded, put back; one an editor still holds is left to it. Run when the
 *  module starts; returns how many were put back. */
int32 PutBackUnfinishedCompiles();
} // namespace McpRig
#endif
