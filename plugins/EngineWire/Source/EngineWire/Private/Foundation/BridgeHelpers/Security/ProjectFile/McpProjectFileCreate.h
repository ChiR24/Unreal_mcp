#pragma once

// A first file at a name: no reader ever sees part of it, and a failed or stopped write leaves nothing at the name.
// POSIX: its bytes written under a name of their own beside it, then put at the name only where none is (a stopped
// write leaves only its own name beside it). Windows: made at the name for no other program, set to go with its handle
// until all of it is written. Where neither can be, it is refused, nothing written.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileOpen.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileContent.h"

namespace McpProjectFileOpen
{
#if WITH_DEV_AUTOMATION_TESTS
// Tests only, on their own thread: a first file cannot be held from its name until all of it is written (POSIX: the
// file system neither moves nor links a file without replacing one; Windows: the file made cannot be set to go).
inline thread_local bool bCannotPlace = false;
#endif
inline bool CannotPlace()
{
#if WITH_DEV_AUTOMATION_TESTS
	return bCannotPlace;
#else
	return false;
#endif
}

// Why a first file was refused (Windows): the file made at the name could not be set to go until all of it is written.
inline const TCHAR* const NoPending = TEXT("the file made there could not be kept from the name until all of it is written, so nothing was written to it, and it is left there empty");

#if !PLATFORM_WINDOWS
// Why CreateStaged put nothing: this file system neither moves nor links without replacing a file.
inline const TCHAR* const CannotStage = TEXT("its file system cannot put a file in place without replacing one, so nothing was written there");

// Bytes put at Leaf only where no file is, written first under a name of their own beside it (Step "staged"). Made as
// a create at Leaf makes it (mode 0664 less the umask, the folder's default access list). Put by a move that never
// replaces, or where the file system has none (EINVAL, ENOTSUP, ENOSYS) by a hard link, which never replaces either;
// refused with CannotStage when it has neither, nothing at Leaf. Taken when a file is at Leaf by then. The staged name
// goes afterwards while it still names this call's file. OutWritten stamps the file put there, with the SHA-1 of Bytes.
inline const TCHAR* CreateStaged(int Folder, const FString& Leaf, TArrayView<const uint8> Bytes, FMcpProjectFileStamp& OutWritten)
{
	const FString Made = BesideName(Leaf, TEXT("mcp-new"));
	const int File = openat(Folder, TCHAR_TO_UTF8(*Made), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0664);
	if (File < 0) return NotOpened;
	struct stat Stat;
	const bool bWritten = WriteAll(File, Bytes) && fstat(File, &Stat) == 0, bCannot = CannotPlace();
	if (bWritten) Step(TEXT("staged"), Made);
	bool bPut = bWritten && !bCannot && MoveWhereNone(Folder, Made, Leaf);
	int Error = bPut || !bWritten ? 0 : bCannot ? ENOSYS : errno;
	const bool bNoMove = Error == EINVAL || Error == ENOTSUP || Error == ENOSYS;
	const bool bLinked = bNoMove && !bCannot && linkat(Folder, TCHAR_TO_UTF8(*Made), Folder, TCHAR_TO_UTF8(*Leaf), 0) == 0;
	if (bNoMove) Error = bLinked ? 0 : bCannot ? ENOSYS : errno;
	bPut = bPut || bLinked;
	if (StillAt(Folder, Made, File)) unlinkat(Folder, TCHAR_TO_UTF8(*Made), 0); // put by a move, it has no name there
	close(File);
	if (bPut) OutWritten = WithContent(StampOf(Stat), Bytes);
	if (bPut || !bWritten) return bPut ? nullptr : TEXT("the write failed");
	return Error == EEXIST ? Taken : bNoMove ? CannotStage : TEXT("it could not be put in place");
}
#endif
} // namespace McpProjectFileOpen
