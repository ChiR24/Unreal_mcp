#pragma once

// One replace or remove at a time in a folder (POSIX): each holds a lock on the folder it changes from its first step
// to its last, so a put-back of what a stopped replace left (PutBackLeftAside) never runs between another's move aside
// and its put, nor another's move aside between a put-back's look and its put.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileOpen.h"
#include "HAL/PlatformTime.h"

#if !PLATFORM_WINDOWS
#include <sys/file.h>

namespace McpProjectFileOpen
{
// How long a call waits for its folder, in seconds (tests shorten it on their own thread).
inline thread_local double FolderWait = 10.0;

inline const TCHAR* const Busy = TEXT("another replace or remove in its folder did not finish in time, so nothing was changed");

// The folder open as Folder locked for this call (flock: every process and every open of the folder waits on it),
// released as Folder is closed; retried until FolderWait passes, then Busy. bHeld false and nullptr where the file
// system keeps no such lock: the call goes on without it, and puts nothing back.
inline const TCHAR* LockFolder(int Folder, bool& bHeld)
{
	bHeld = false;
	const double Until = FPlatformTime::Seconds() + FolderWait;
	while (flock(Folder, LOCK_EX | LOCK_NB) != 0)
	{
		if (errno != EWOULDBLOCK && errno != EINTR) return nullptr;
		if (FPlatformTime::Seconds() >= Until) return Busy;
		FPlatformProcess::Sleep(0.002f);
	}
	bHeld = true;
	return nullptr;
}
} // namespace McpProjectFileOpen
#endif
