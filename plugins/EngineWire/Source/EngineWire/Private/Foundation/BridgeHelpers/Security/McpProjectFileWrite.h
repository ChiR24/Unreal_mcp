#pragma once

#include "CoreMinimal.h"

/**
 * Writes Bytes over the file at AbsolutePath, a path the project-file resolver accepted, making the folders it needs.
 * The resolver's check (inside the project, no link on the way) and the write are apart in time, and a link made in
 * between sent the write outside the project: here the file is opened first, and what was opened must be that path
 * before a byte is written. False with OutError otherwise, with nothing written outside the project. Exported, as the
 * bridge modules (the RigLogic bridge's .dna files) write project files through it too.
 */
ENGINEWIRE_API bool McpWriteProjectFile(const FString& AbsolutePath, TArrayView<const uint8> Bytes, FString& OutError);

/** McpWriteProjectFile for text, written as UTF-8 without a byte-order mark. */
ENGINEWIRE_API bool McpWriteProjectText(const FString& AbsolutePath, const FString& Text, FString& OutError);

/** What names a file itself on disk: its volume and index (device and inode), size and last write time. Unset (bValid
 *  false) where no plain file is. Equal only when both are set and every field agrees. */
struct FMcpProjectFileStamp
{
	bool bValid = false;
	uint64 Volume = 0;
	uint64 Index = 0;
	int64 Size = 0;
	int64 Modified = 0;
	bool operator==(const FMcpProjectFileStamp& Other) const
	{
		return bValid && Other.bValid && Volume == Other.Volume && Index == Other.Index && Size == Other.Size && Modified == Other.Modified;
	}
};

/** McpWriteProjectFile that names what it wrote: OutWritten stamps the file this write opened, taken through that open
 *  as the write ends (also when it failed part way), so a caller tells its own bytes from another writer's; unset when
 *  nothing was opened. bCreate: only where no file is, so the file stamped is one this write made (a file there by then,
 *  another writer's, is refused and left as it is, and nothing is stamped). */
ENGINEWIRE_API bool McpWriteProjectFileStamped(const FString& AbsolutePath, TArrayView<const uint8> Bytes, bool bCreate, FMcpProjectFileStamp& OutWritten, FString& OutError);

/** The stamp of the plain file at AbsolutePath inside the project, reached as McpWriteProjectFile reaches it (no link
 *  on the way, none at the end); unset otherwise. Taken right after a write that made the file, it names what it made. */
ENGINEWIRE_API FMcpProjectFileStamp McpStampProjectFile(const FString& AbsolutePath);

/** Removes the file at AbsolutePath inside the project only while it is still the file Made stamps, reached the same
 *  way (a link on the way or at the end is never followed): true when it was removed or nothing is there; false with
 *  OutError, removing nothing, when another file is there now (another writer's: left as it is) or the path leaves the
 *  project. What a step undoes when it made a file where there was none. */
ENGINEWIRE_API bool McpRemoveProjectFile(const FString& AbsolutePath, const FMcpProjectFileStamp& Made, FString& OutError);
