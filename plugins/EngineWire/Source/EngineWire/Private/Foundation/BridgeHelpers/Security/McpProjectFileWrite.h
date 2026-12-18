#pragma once

#include "CoreMinimal.h"
#include "Misc/SecureHash.h"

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

/** What names a file itself on disk: its volume and index (device and inode), size and last write time, and where the
 *  stamp was taken as its bytes were read or written whole (McpReadProjectFile, McpWriteProjectFileStamped,
 *  McpReplaceProjectFile), their SHA-1, so a write in place that keeps the size and sets the write time back still
 *  tells it apart. Unset (bValid false) where no plain file is. Equal only when both are set and every field agrees,
 *  the SHA-1 too where both have one. */
struct FMcpProjectFileStamp
{
	bool bValid = false;
	uint64 Volume = 0;
	uint64 Index = 0;
	int64 Size = 0;
	int64 Modified = 0;
	bool bHashed = false;
	FSHAHash Content;
	bool operator==(const FMcpProjectFileStamp& Other) const
	{
		return bValid && Other.bValid && Volume == Other.Volume && Index == Other.Index && Size == Other.Size && Modified == Other.Modified
			&& (!bHashed || !Other.bHashed || Content == Other.Content);
	}
};

/** McpWriteProjectFile that names what it wrote: OutWritten stamps the file this write opened, taken through that
 *  open as the write ends (also when it failed part way), so a caller tells its own bytes from another writer's
 *  (with the SHA-1 of Bytes when they were all written); unset when nothing was opened. bCreate: only where no file
 *  is, so the file stamped is one this write made, its bytes written first under a name of their own beside it and
 *  put at the name with a move that never replaces a file (Windows: opened for no other program and kept only once
 *  all of it is written), so the name never shows part of them and a failed or stopped write leaves nothing there
 *  (a file there by then, another writer's, is refused and left as it is, and nothing is stamped). Where that cannot be
 *  (a file system that neither moves nor links a file without replacing one; Windows: the file made cannot be set to
 *  go), it is refused and nothing is written (Windows leaves the empty file it made). */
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
 *  unset: only where no file is, as McpWriteProjectFileStamped with bCreate), compared and replaced as one step.
 *  POSIX: the bytes go to a file of their own in a folder beside it that no other user can enter (so no other user's
 *  program opens them before they are put at the name, whatever access they are given there), closed to other users
 *  before a byte is in it (no access list passed down from the folder), the file there is moved aside within its
 *  folder (where no writer that opens it by its name reaches it) and compared through a descriptor held on it (its
 *  bytes too, where Expected carries their SHA-1, stamped again once they are read), the new file given its owner and
 *  group, then its access list, then its mode bits (so it never lets in anyone the file there does not; refused, the
 *  file left as it is, when it cannot be or when that access changes as it is given), and put at the name only where
 *  none is (moves that never replace a file); a file that is not Expected goes back, and one a program that had it
 *  open writes while it is replaced is kept beside it, named. What such a program writes through that open after the
 *  last check (right after the file is removed) reaches the removed file and is not kept, as after any save that
 *  renames a file over another. The name it is moved aside to is this step's: a file another program puts there is
 *  never moved or removed for it (checked by device and inode right before; one put there between that check and the
 *  move or removal is not seen). Windows: compared and written through one handle that lets no other program write,
 *  rename or remove it meanwhile (one that has it open for writing fails the open). OutWritten stamps the file put
 *  there, whenever it was put (with the SHA-1 of Bytes). False with OutError, changing nothing another writer made,
 *  otherwise: another file there now, none there any more, a file put there meanwhile (the one that was there kept
 *  beside it, named), a file put or written at the name as the new one was put there (left as it is, the one that was
 *  there kept beside it, named, while it is still aside; OutWritten still stamps the file put there), a write to the
 *  file replaced as it was replaced (kept beside it, named), no second name to keep such a write by (a file system
 *  with no hard links: the one that was there kept beside it, named), or another file at its aside name (left there,
 *  named). Before all this, when no file is at the name, a replace of it that stopped between moving the file there
 *  aside and putting its new file there (its process no longer running and both still beside the name, numbered alike
 *  by that replace, the names marking a long name with a hash of the whole; never while a running process has a file
 *  aside from it) is undone: that file is put back at the name, the new file removed, and nothing is written, the
 *  reply naming them. A remove moves a file aside under a name of its own, which this never puts back. POSIX: a
 *  replace or remove holds a lock on the folder from its first step to its last, so none runs between another's steps;
 *  one that waits for it too long is refused, nothing changed (where the file system keeps no such lock, the replace
 *  goes on and puts nothing back). What a step uses to write over a file it kept, and to put a kept file back over its
 *  own. */
ENGINEWIRE_API bool McpReplaceProjectFile(const FString& AbsolutePath, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected, FMcpProjectFileStamp& OutWritten, FString& OutError);

/** Removes the file at AbsolutePath inside the project only while it is still the file Made stamps, reached the same way
 *  (a link on the way or at the end is never followed), compared and removed as one step (POSIX: moved aside within its
 *  folder first and compared there through a descriptor held on it, right before it goes and right after, put back when
 *  it is not Made, a file another program puts at the aside name left as it is (as for McpReplaceProjectFile), and a
 *  write through an earlier open after the last check not kept; Windows: through one handle that
 *  lets no other program write it meanwhile): true when it was removed or nothing is there; false with OutError when
 *  another file is there now (another writer's: left as it is), a program that had it open wrote to it as it went (what
 *  it wrote kept beside it, named), no second name could be made to keep such a write by (put back), another file is at
 *  its aside name, another replace or remove in the folder held it too long (as for McpReplaceProjectFile), or the path
 *  leaves the project. What a step undoes when it made a file where there was none. */
ENGINEWIRE_API bool McpRemoveProjectFile(const FString& AbsolutePath, const FMcpProjectFileStamp& Made, FString& OutError);
