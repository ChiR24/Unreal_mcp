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

/** The bytes (with MaxBytes > 0, only the first MaxBytes) and stamp of the plain file at AbsolutePath inside the
 *  project, reached as McpWriteProjectFile reaches it and read through the one open the stamp is taken from (Windows:
 *  no other program writes it meanwhile): what a step keeps before it writes, so a later replace tells whether the file
 *  is still that one. True with OutStamp unset when no file is there; false with OutError when one is there and cannot
 *  be read whole, changed while it was read (POSIX: stamped again after the read), or is not a plain file (a pipe there
 *  is never waited on), or the path leaves the project. */
ENGINEWIRE_API bool McpReadProjectFile(const FString& AbsolutePath, TArray<uint8>& OutBytes, FMcpProjectFileStamp& OutStamp, FString& OutError, int64 MaxBytes = 0);

/** Puts Bytes at AbsolutePath inside the project only while the file there is still the one Expected stamps (Expected
 *  unset: only where no file is), compared and replaced as one step. POSIX: the bytes go to a file of their own beside
 *  it, closed to other users before a byte is in it (no access list passed down from the folder); the file there, held
 *  open, is compared through that descriptor and its owner and group given to the new file (refused, the file left as
 *  it is, when they cannot be); the new file then swaps places with it as one step (the name names one of the two at
 *  every moment, an exit between steps too), still closed to other users, and what the swap took out is compared again
 *  where nothing that opens it by its name reaches it: still the file held, unwritten since (when not, the new bytes
 *  are swapped back out, that file at the name again, and they are kept beside it, named, never removed: a program may
 *  have opened them meanwhile). Only then does the new file get that file's access list, then its mode bits, read as
 *  they were when it left the name, so it never lets in anyone that file no longer did by then (when they cannot be
 *  given, it is swapped back out the same way); access set on the new file by name after the swap is newer and stays. A
 *  file system that cannot swap has the file there moved aside first, compared and its access given there the same way
 *  (put back when it changed), and the new one put at the name only where none is (moves that never replace a file; the
 *  name holds neither between the two). The file replaced is compared again right before it is removed and right after:
 *  one a program that had it open writes while it is replaced is kept beside it, named. What such a program writes
 *  through that open after the last check (right after the file is removed) reaches the removed file and is not kept,
 *  as after any save that renames a file over another. The name beside the file that the file replaced is at is this
 *  step's: a file another program puts there is never removed for it (checked by device and inode right before; one put
 *  there between that check and the removal is not seen). Windows: compared and written through one handle that lets no
 *  other program write, rename or remove it meanwhile (one that has it open for writing fails the open). OutWritten
 *  stamps the file put there, whenever it was put. False with OutError, changing nothing another writer made,
 *  otherwise: another file there now, none there any more, a file put there meanwhile (left there; one already moved
 *  aside then kept beside it, named), a write to it since it was checked or access that cannot be given (it stays, the
 *  new bytes kept beside it when they were at the name), a write to the file replaced as it was replaced (kept beside
 *  it, named), no second name to keep such a write by (a file system with no hard links: the one that was there kept
 *  beside it, named), or another file at the name beside it the replaced file is at (left there, named). What a step
 *  uses to write over a file it kept, and to put a kept file back over its own. */
ENGINEWIRE_API bool McpReplaceProjectFile(const FString& AbsolutePath, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected, FMcpProjectFileStamp& OutWritten, FString& OutError);

/** Removes the file at AbsolutePath inside the project only while it is still the file Made stamps, reached the same way
 *  (a link on the way or at the end is never followed), compared and removed as one step (POSIX: moved aside within its
 *  folder first and compared there through a descriptor held on it, right before it goes and right after, put back when
 *  it is not Made, a file another program puts at the aside name left as it is (as for McpReplaceProjectFile), and a
 *  write through an earlier open after the last check not kept; Windows: through one handle that
 *  lets no other program write it meanwhile): true when it was removed or nothing is there; false with OutError when
 *  another file is there now (another writer's: left as it is), a program that had it open wrote to it as it went (what
 *  it wrote kept beside it, named), no second name could be made to keep such a write by (put back), another file is at
 *  its aside name, or the path leaves the project. What a step undoes when it made a file where there
 *  was none. */
ENGINEWIRE_API bool McpRemoveProjectFile(const FString& AbsolutePath, const FMcpProjectFileStamp& Made, FString& OutError);
