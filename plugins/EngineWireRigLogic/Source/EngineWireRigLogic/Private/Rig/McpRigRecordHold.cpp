// Copyright (c) 2025 EngineWire Contributors
#include "Rig/McpRigCompileRecord.h"

#if MCP_HAS_RIGLOGIC
#include "Misc/Paths.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace McpRig
{
ERecordHold FRecordHold::Take(const FString& Folder, FString& OutWhy)
{
	LetGo();
	File = Folder / TEXT("held");
	bool bNoLocks = false;
#if PLATFORM_WINDOWS
	// Shared with no one, and gone with its last handle.
	const HANDLE Opened = CreateFileW(*File, GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
	if (Opened != INVALID_HANDLE_VALUE) Handle = reinterpret_cast<UPTRINT>(Opened);
#else
	// Again where its last holder removed the file between this open and this lock: the one locked must be the one there.
	for (int Try = 0, Error = 0; Handle == 0 && Error == 0 && Try < 8; ++Try)
	{
		const int Opened = open(TCHAR_TO_UTF8(*File), O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
		int Locked = Opened >= 0 ? flock(Opened, LOCK_EX | LOCK_NB) : -1;
		while (Opened >= 0 && Locked != 0 && errno == EINTR) Locked = flock(Opened, LOCK_EX | LOCK_NB);
		Error = Locked == 0 ? 0 : errno;
		bNoLocks = Opened >= 0 && (Error == ENOLCK || Error == ENOSYS || Error == EOPNOTSUPP || Error == ENOTSUP || Error == EINVAL);
		struct stat Held, Named;
		if (Locked == 0 && fstat(Opened, &Held) == 0 && lstat(TCHAR_TO_UTF8(*File), &Named) == 0 && Held.st_dev == Named.st_dev && Held.st_ino == Named.st_ino)
			Handle = UPTRINT(Opened) + 1;
		else if (Opened >= 0) close(Opened);
	}
#endif
	if (Handle == 0) OutWhy = FString::Printf(TEXT("'%s' could not be %s."), *File, bNoLocks ? TEXT("locked: its file system has no locks") : TEXT("made and locked"));
	return Handle != 0 ? ERecordHold::Held : bNoLocks ? ERecordHold::NoLocks : ERecordHold::Refused;
}

void FRecordHold::LetGo()
{
	if (Handle == 0) return;
#if PLATFORM_WINDOWS
	CloseHandle(reinterpret_cast<HANDLE>(Handle));
#else
	unlink(TCHAR_TO_UTF8(*File)); // while still held: a file at the name is never one another editor has locked
	close(int(Handle - 1));
#endif
	Handle = 0;
}
} // namespace McpRig
#endif
