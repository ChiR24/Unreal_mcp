#pragma once

// A first file at a name (POSIX): its bytes written under a name of their own beside it, then put at the name only
// where none is, so the name never shows part of them, a failed write leaves nothing there, and a stopped one leaves
// only its own name beside it.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileOpen.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileContent.h"

#if !PLATFORM_WINDOWS
namespace McpProjectFileOpen
{
// Why CreateStaged put nothing: this file system neither moves nor links without replacing a file.
inline const TCHAR* const CannotStage = TEXT("its file system cannot put a file in place without replacing one");

// Bytes put at Leaf only where no file is, written first under a name of their own beside it (Step "staged"). Made as
// a create at Leaf makes it (mode 0664 less the umask, the folder's default access list). Put by a move that never
// replaces, or where the file system has none (EINVAL, ENOTSUP, ENOSYS) by a hard link, which never replaces either;
// CannotStage when it has neither. Taken when a file is at Leaf by then. The staged name goes afterwards while it still
// names this call's file. OutWritten stamps the file put there, with the SHA-1 of Bytes.
inline const TCHAR* CreateStaged(int Folder, const FString& Leaf, TArrayView<const uint8> Bytes, FMcpProjectFileStamp& OutWritten)
{
	const FString Made = BesideName(Leaf, TEXT("mcp-new"));
	const int File = openat(Folder, TCHAR_TO_UTF8(*Made), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0664);
	if (File < 0) return NotOpened;
	struct stat Stat;
	const bool bWritten = WriteAll(File, Bytes) && fstat(File, &Stat) == 0;
	if (bWritten) Step(TEXT("staged"), Made);
	bool bPut = bWritten && MoveWhereNone(Folder, Made, Leaf);
	int Error = bPut || !bWritten ? 0 : errno;
	const bool bNoMove = Error == EINVAL || Error == ENOTSUP || Error == ENOSYS;
	const bool bLinked = bNoMove && linkat(Folder, TCHAR_TO_UTF8(*Made), Folder, TCHAR_TO_UTF8(*Leaf), 0) == 0;
	if (bNoMove) Error = bLinked ? 0 : errno;
	bPut = bPut || bLinked;
	if ((!bPut || bLinked) && StillAt(Folder, Made, File)) unlinkat(Folder, TCHAR_TO_UTF8(*Made), 0);
	close(File);
	if (bPut) OutWritten = WithContent(StampOf(Stat), Bytes);
	if (bPut || !bWritten) return bPut ? nullptr : TEXT("the write failed");
	return Error == EEXIST ? Taken : bNoMove ? CannotStage : TEXT("it could not be put in place");
}
} // namespace McpProjectFileOpen
#endif
