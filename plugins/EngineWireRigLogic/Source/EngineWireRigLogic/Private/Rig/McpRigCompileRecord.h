// Copyright (c) 2025 EngineWire Contributors
#pragma once

// compile_rig_profile's outputs recorded on disk as its final step writes them (Saved/EngineWire/RigCompiles/<id>/):
// for each output file, a copy of its bytes as kept, the file this call left there (its stamp) and whether a write of it
// is under way (with the stamp of the file it is about to put there, where the writer tells it). The folder is this
// user's alone, as the copies are of files others may not be let read, and a record in one that others may write in is
// never acted on. A compile the editor did not finish (it closed or stopped between two of its writes) is put back at the
// editor's next start, whole or not at all: where every file it wrote is still the one it left, each goes back to the
// file kept; where one is not, cannot be told, or could not be changed now (read-only, say), all stay as they are, so its
// outputs still belong together. They are then named in the log, their copies kept beside the record with a note of
// whose each is.
// The editor holds its record while the compile runs, so another one that starts on the project (a second editor, a
// commandlet) leaves a compile under way alone.

#include "Rig/McpRigProfile.h"

#if MCP_HAS_RIGLOGIC
namespace McpRig
{
/** What came of taking a record's hold: no lock can be had where the file system has none, by any editor. */
enum class ERecordHold : uint8 { Held, NoLocks, Refused };

/** One record held by the editor whose compile it is: the file "held" in its folder, locked until it is let go or the
 *  editor stops, however it stops (the system lets go of it then). */
class FRecordHold
{
public:
	FRecordHold() = default;
	FRecordHold(const FRecordHold&) = delete;
	FRecordHold& operator=(const FRecordHold&) = delete;
	/** Held now, else OutWhy says why not (Refused: another editor holds it, or its file could not be made or locked). */
	ERecordHold Take(const FString& Folder, FString& OutWhy);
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
	/** Ended: the compile finished, or its failure was put back. False, OutWhy saying why: it still stands and is held,
	 *  and the editor's next start would put back what it tells of, so the compile must not be told as finished. */
	bool End(FString& OutWhy);
	/** Kept for recovery by hand instead (Left: what could not be put back, and why): a note of that stays, with the
	 *  copies and whose each is, and the record goes so no start acts on it (it stays when that note cannot be written:
	 *  it alone says whose they are). Returns the folder, from the project's (a reply shows no full path), or empty when
	 *  no compile was begun or no note could be written there. */
	FString Keep(const TArray<FString>& Left);
	~FCompileRecord();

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
