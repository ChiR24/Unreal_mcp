#pragma once

// Where a replace's new bytes wait until they are put at the name (POSIX): a folder of their own beside it, which no
// other user can enter, so whatever access the new file is given there, no other user's program opens it before it is
// moved out to the name, and a replace refused as that access is checked never let anyone read it.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileOpen.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileAccess.h"

#if !PLATFORM_WINDOWS
namespace McpProjectFileOpen
{
// The folder open as Folder closed to all but this user: mode 0700, and no access list of its own or to pass down
// (Linux: its default list goes too). False when it cannot be.
inline bool ShutFolder(int Folder)
{
#if PLATFORM_LINUX
	if (fremovexattr(Folder, "system.posix_acl_default") != 0 && errno != ENODATA && errno != ENOTSUP) return false;
#endif
	return OwnOnly(Folder) && fchmod(Folder, 0700) == 0;
}

// A replace's new file: the folder ".<leaf>.mcp-new-<process>-<n>" made beside the name (n the replace's own, which
// its file moved aside shares) and shut (ShutFolder) before anything is in it, and in it a file named as the leaf,
// made only where none is, for this user alone (mode 0600). File -1 when either could not be made.
struct FStagedFile
{
	FString Name; // the folder's name beside the leaf
	int Folder = -1;
	int File = -1;
	FStagedFile(int Parent, const FString& Leaf, uint32 Number) : Name(BesideName(Leaf, TEXT("mcp-new"), Number))
	{
		Folder = mkdirat(Parent, TCHAR_TO_UTF8(*Name), 0700) == 0 ? openat(Parent, TCHAR_TO_UTF8(*Name), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) : -1;
		File = Folder >= 0 && ShutFolder(Folder) ? openat(Folder, TCHAR_TO_UTF8(*Leaf), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
	}
	// Once the replace is done: the file goes when it was not put at the name (only the file this call made, part
	// written too), then the folder, while its name is still this one's (emptied: anything else in it keeps it).
	void Drop(int Parent, const FString& Leaf, bool bPut)
	{
		if (File >= 0 && !bPut && StillAt(Folder, Leaf, File)) unlinkat(Folder, TCHAR_TO_UTF8(*Leaf), 0);
		if (File >= 0) close(File);
		if (Folder >= 0 && StillAt(Parent, Name, Folder)) unlinkat(Parent, TCHAR_TO_UTF8(*Name), AT_REMOVEDIR);
		if (Folder >= 0) close(Folder);
	}
};

// A stopped replace's folder Name beside Leaf in Folder removed with the new file it holds: false when it is kept (not
// such a folder, or something else is in it).
inline bool DropStagedFolder(int Folder, const FString& Name, const FString& Leaf)
{
	const int Staged = openat(Folder, TCHAR_TO_UTF8(*Name), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (Staged >= 0) unlinkat(Staged, TCHAR_TO_UTF8(*Leaf), 0);
	if (Staged >= 0) close(Staged);
	return Staged >= 0 && unlinkat(Folder, TCHAR_TO_UTF8(*Name), AT_REMOVEDIR) == 0;
}
} // namespace McpProjectFileOpen
#endif
