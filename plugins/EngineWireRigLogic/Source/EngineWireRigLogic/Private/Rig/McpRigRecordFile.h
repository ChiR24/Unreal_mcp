// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The file a compile's record is kept in (McpRigCompileRecord.h), in the record's folder. It is never written over: the
// next one goes whole beside it (record-next.json), then takes its place, so one that says how far the compile was is
// there whenever the editor stops, on Windows too, where a write in place can leave part of a file. The compile goes on
// only once its next record is in place, so the one before it still tells all that was written. A record ends when its
// files are removed; one that cannot be (on Windows another program may have it open) stays with a file beside it that
// says it ended (record-ended.txt), so no start puts back a compile that finished.

#include "Rig/McpRigProfile.h"

#if MCP_HAS_RIGLOGIC
class FJsonObject;

namespace McpRig
{
/** A stamp as a record holds it: none, or each field (64-bit numbers as strings, the SHA-1 as hex). */
TSharedRef<FJsonObject> StampJson(const FMcpProjectFileStamp& Stamp);
/** The stamp read back; invalid where it is none. */
FMcpProjectFileStamp StampOf(const TSharedPtr<FJsonObject>& Json);

/** Record put in place in Folder. False, OutWhy saying why: the one before it, or this one, is there whole. */
bool WriteRecord(const FString& Folder, const TSharedRef<FJsonObject>& Record, FString& OutWhy);
/** Whether a record that has not ended, or part of a first one, is in Folder. */
bool HasRecord(const FString& Folder);
/** What a record's folder holds: a whole record; a damaged one; only part of a first one, so its compile had written
 *  nothing yet; or one that could not be read now (another program holds it, say), which a later start may read. */
enum class ERecordFound : uint8 { Whole, Damaged, PartOfFirst, Unread };
/** The latest whole record in Folder, null where none is. */
TSharedPtr<FJsonObject> ReadRecord(const FString& Folder, ERecordFound& OutFound);
/** What came of ending a record: its files are gone; or one stays, said to have ended; or it still stands. */
enum class ERecordEnd : uint8 { Gone, Marked, Standing };
/** The record ended, so no start acts on it any more; where it still stands OutWhy says why. */
ERecordEnd EndRecord(const FString& Folder, FString& OutWhy);
/** Whether Folder's record was only said to have ended: a file of it may still be there. */
bool IsMarkedEnded(const FString& Folder);
} // namespace McpRig
#endif
