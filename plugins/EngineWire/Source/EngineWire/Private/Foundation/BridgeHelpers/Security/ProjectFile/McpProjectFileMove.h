#pragma once

// How the project-file writer moves a file within its folder (POSIX) to replace or remove it: each move one step that
// never replaces a file (renameat2 RENAME_NOREPLACE, renameatx_np RENAME_EXCL) or that swaps two (RENAME_EXCHANGE,
// RENAME_SWAP), so a file is checked where no writer that opens it by its name reaches it, through a descriptor held
// on it, nothing another writer put at a name is ever replaced, and a replaced file's name never goes empty where the
// file system can swap.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileOpen.h"

#if !PLATFORM_WINDOWS
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#if PLATFORM_LINUX
#include <sys/syscall.h>
#endif

namespace McpProjectFileOpen
{
#if PLATFORM_LINUX
// renameat2's number, for a toolchain whose headers name none (its libc has no wrapper either).
#if defined(SYS_renameat2)
inline constexpr long RenameAt2 = SYS_renameat2;
#elif defined(__x86_64__)
inline constexpr long RenameAt2 = 316;
#elif defined(__aarch64__)
inline constexpr long RenameAt2 = 276;
#endif
#endif

// The file at From moved to To within Folder only where nothing is at To, as one step that never replaces: false
// (errno EEXIST) when a file is at To, From then left as it is. A file system that cannot move without replacing
// refuses the move (errno), so nothing is replaced there either.
inline bool MoveWhereNone(int Folder, const FString& From, const FString& To)
{
	const FTCHARToUTF8 Source(*From), Target(*To);
#if PLATFORM_LINUX
	return syscall(RenameAt2, Folder, Source.Get(), Folder, Target.Get(), 1u /* RENAME_NOREPLACE */) == 0;
#elif PLATFORM_APPLE
	return renameatx_np(Folder, Source.Get(), Folder, Target.Get(), RENAME_EXCL) == 0;
#else
	errno = ENOTSUP;
	return false;
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
// Tests only, on the thread that sets it: SwapFiles fails as it does on a file system that cannot swap.
inline thread_local bool bCannotSwap = false;
#endif

// The files at A and B within Folder swapped as one step (renameat2 RENAME_EXCHANGE, renameatx_np RENAME_SWAP), so each
// name names one of the two at every moment: false (errno) when they could not be, nothing moved: ENOENT when one is
// gone; EINVAL, ENOTSUP or ENOSYS when the file system cannot swap.
inline bool SwapFiles(int Folder, const FString& A, const FString& B)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (bCannotSwap)
	{
		errno = EINVAL;
		return false;
	}
#endif
	const FTCHARToUTF8 First(*A), Second(*B);
#if PLATFORM_LINUX
	return syscall(RenameAt2, Folder, First.Get(), Folder, Second.Get(), 2u /* RENAME_EXCHANGE */) == 0;
#elif PLATFORM_APPLE
	return renameatx_np(Folder, First.Get(), Folder, Second.Get(), RENAME_SWAP) == 0;
#else
	errno = ENOTSUP;
	return false;
#endif
}

// The file at Leaf moved aside within its folder to a name no file has (Step "aside"), where no writer that opens it
// by its name reaches it, and opened there: OutHeld (-1 when it could not be) is what the checks go through, so they
// compare the file itself, not whatever has the name then. False with Error ENOENT when nothing is at Leaf; a link or a
// folder there is never moved (EPERM).
inline bool MoveAside(int Folder, const FString& Leaf, FString& OutAside, int& OutHeld, int& Error)
{
	OutHeld = -1;
	if (!StampIn(Folder, Leaf, Error).bValid)
	{
		Error = Error == ENOENT ? ENOENT : EPERM;
		return false;
	}
	OutAside = BesideName(Leaf, TEXT("mcp-aside"));
	Step(TEXT("aside"), OutAside);
	const bool bMoved = MoveWhereNone(Folder, Leaf, OutAside);
	Error = bMoved ? 0 : errno;
	if (bMoved) OutHeld = openat(Folder, TCHAR_TO_UTF8(*OutAside), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	return bMoved;
}

// Why the file held open is not Expected, compared through its descriptor (nullptr when it is).
inline const TCHAR* NotExpected(int Held, const FMcpProjectFileStamp& Expected)
{
	struct stat Stat;
	if (Held < 0 || fstat(Held, &Stat) != 0) return TEXT("it could not be opened to be checked, and it is left as it is");
	return StampOf(Stat) == Expected ? nullptr : OtherFile;
}

// Whether Name in Folder still names the file held as Held (its device and inode), so a file another program put at a
// name this step moved a file to is never moved or removed for it. One put there between this check and the move or
// removal right after it is not seen: no POSIX call moves or removes a name only while it names a given file.
inline bool StillAt(int Folder, const FString& Name, int Held)
{
	struct stat At, Was;
	return fstatat(Folder, TCHAR_TO_UTF8(*Name), &At, AT_SYMLINK_NOFOLLOW) == 0 && fstat(Held, &Was) == 0 && At.st_dev == Was.st_dev && At.st_ino == Was.st_ino;
}

// What a step says when the name it moved a file aside (or swapped it out) to names another program's file now.
inline FString AsideTaken(const FString& Aside)
{
	return FString::Printf(TEXT("another program put a file at %s, where it was moved, and that file is left as it is"), *Aside);
}

// A file moved aside (held open as Held, or -1 when it could not be opened there) put back at Leaf: Why, and when
// another file was put at Leaf meanwhile, that the one moved aside stays beside it, and where.
inline FString MoveBack(int Folder, int Held, const FString& Aside, const FString& Leaf, const TCHAR* Why)
{
	if (Held >= 0 && !StillAt(Folder, Aside, Held)) return FString::Printf(TEXT("%s; %s"), Why, *AsideTaken(Aside));
	if (MoveWhereNone(Folder, Aside, Leaf)) return Why;
	return FString::Printf(TEXT("%s; %s, so it is kept beside it as %s"), Why, errno == EEXIST ? TEXT("another file was put there meanwhile") : TEXT("it could not be put back"), *Aside);
}

// The file moved aside or swapped out (now at Aside, held open as Held) removed while it is still Expected and still at
// Aside: a program that had it open before it was moved can still write it, so it is compared again right before it goes (changed: put back
// at Leaf with bPutBack, else kept at Aside, and the text says so) and right after (changed as it went: what was written
// is kept beside Leaf, named); a file another program put at Aside is left as it is. Before it goes it gets a second
// name beside Leaf (a hard link: the same file, its access too), so what is written into it as it goes keeps a name
// until the check after; where none can be made (a file system with no hard links, the name taken) it does not go: put
// back with bPutBack, else kept at Aside. Empty when it went unchanged.
inline FString RemoveAside(int Folder, const FString& Leaf, const FString& Aside, int Held, const FMcpProjectFileStamp& Expected, bool bPutBack)
{
	const TCHAR* const Wrote = TEXT("another program wrote to it since it was checked, and it is left as it is");
	if (NotExpected(Held, Expected)) return bPutBack ? MoveBack(Folder, Held, Aside, Leaf, Wrote) : FString::Printf(TEXT("another program wrote to the file that was there since it was checked, and it is kept beside it as %s"), *Aside);
	if (!StillAt(Folder, Aside, Held)) return FString::Printf(TEXT("%s not removed: %s"), bPutBack ? TEXT("it was") : TEXT("the file that was there was"), *AsideTaken(Aside));
	const FString Spare = BesideName(Leaf, TEXT("mcp-kept"));
	const TCHAR* const NoSpare = TEXT("it could not be given a second name to keep what a program still writing it adds, so it was not removed");
	if (linkat(Folder, TCHAR_TO_UTF8(*Aside), Folder, TCHAR_TO_UTF8(*Spare), 0) != 0) return bPutBack ? MoveBack(Folder, Held, Aside, Leaf, NoSpare) : FString::Printf(TEXT("the file that was there: %s, and is kept beside it as %s"), NoSpare, *Aside);
	// Why, the second name gone first (when it still names the file).
	const auto DropSpare = [&](const FString& Why) { if (StillAt(Folder, Spare, Held)) unlinkat(Folder, TCHAR_TO_UTF8(*Spare), 0); return Why; };
	if (unlinkat(Folder, TCHAR_TO_UTF8(*Aside), 0) != 0) return DropSpare(bPutBack ? MoveBack(Folder, Held, Aside, Leaf, TEXT("it could not be removed")) : FString::Printf(TEXT("the file that was there could not be removed, and is kept beside it as %s"), *Aside));
	Step(TEXT("removed"), Aside);
	if (!NotExpected(Held, Expected)) return DropSpare(FString());
	return FString::Printf(TEXT("another program wrote to the file that was there as it was removed, and what it wrote is kept beside it as %s"), *Spare);
}

// The new file Made (open as File, closed to all but its owner, given the owner and group of the file held as Held)
// put at Leaf in place of Held, which was compared with Expected: swapped with it as one step, so Leaf names one of the
// two at every moment, an exit between steps too. The new bytes stay closed to other users at Leaf until the file the
// swap took out is compared again where no writer that opens it by its name reaches it: still Held, still Expected.
// When it is not, they go back out, that file is at Leaf again, and they are kept beside it, named, as a program may
// have opened them meanwhile (a file another program moved onto Leaf meanwhile is what goes back out instead: kept
// beside it, named as that program's). Only then do they get that file's access (KeepAccess), read once it left the
// name: a change made to it before is carried over, none stale. Access set on the new bytes by name after the swap
// is newer and stays (one made in the few calls KeepAccess takes can be overwritten by the file's). A file system
// that cannot swap has the file at Leaf moved aside first, compared there and its access given the same way (put back
// when it changed), and the new one put only where none is, Leaf naming neither between the two moves. Step "ready"
// before the first move, "out" once that file is out of the name, "checked" once it passed. bShown when the new bytes were at Leaf at any moment, bPut
// when they are there now, the one they replaced then at OutAside (Made after a swap). Empty, or why they are not in
// place (with bPut: what is left beside it).
inline FString PutInPlace(int Folder, const FString& Leaf, const FString& Made, int File, int Held, const FMcpProjectFileStamp& Expected, FString& OutAside, bool& bPut, bool& bShown)
{
	// Why the file at Name is not the one checked as it was checked; nullptr when it is.
	const auto Changed = [&](const FString& Name) -> const TCHAR*
	{
		if (!StillAt(Folder, Name, Held)) return Taken;
		return NotExpected(Held, Expected) ? TEXT("another program wrote to it since it was checked, and it is left as it is") : nullptr;
	};
	FAccess Staged, Now, Given;
	if (!ReadAccess(File, Staged)) return TEXT("the new bytes could not be checked, so it is left as it is");
	Step(TEXT("ready"), Made);
	OutAside = Made;
	bPut = bShown = SwapFiles(Folder, Made, Leaf);
	const int Error = errno;
	if (bShown)
	{
		Step(TEXT("out"), Made);
		const TCHAR* Why = Changed(Made);
		// Access set on the new bytes by name since the swap is newer than the file's, and stays.
		const bool bSetSince = !Why && ReadAccess(File, Now) && !(Now == Staged);
		if (!Why && !bSetSince) Why = KeepAccess(Held, File, Leaf, Given);
		if (!Why)
		{
			Step(TEXT("checked"), Made);
			return FString();
		}
		bPut = !SwapFiles(Folder, Made, Leaf);
		if (bPut) return FString::Printf(TEXT("%s; it could not be put back, and is kept beside it as %s"), Why, *Made);
		if (StillAt(Folder, Made, File)) return FString::Printf(TEXT("%s; the new bytes were at its name for a moment and are kept beside it as %s"), Why, *Made);
		return FString::Printf(TEXT("%s; a file another program put at its name meanwhile is kept beside it as %s"), Why, *Made);
	}
	if (Error == ENOENT) return Gone;
	if (Error != EINVAL && Error != ENOTSUP && Error != ENOSYS) return TEXT("it could not be put in place, and it is left as it is");
	int Moved = -1, MoveError = 0;
	if (!MoveAside(Folder, Leaf, OutAside, Moved, MoveError)) return MoveError == ENOENT ? Gone : MoveError == EPERM ? OtherFile : TEXT("it could not be moved aside to be put in place, and it is left as it is");
	Step(TEXT("out"), OutAside);
	FString Why;
	const TCHAR* Other = Changed(OutAside);
	if (!Other) Other = KeepAccess(Held, File, Made, Given);
	if (Other) Why = MoveBack(Folder, Moved, OutAside, Leaf, Other);
	else
	{
		Step(TEXT("checked"), OutAside);
		bPut = bShown = MoveWhereNone(Folder, Made, Leaf);
		if (!bPut) Why = errno == EEXIST ? FString::Printf(TEXT("%s; the one that was there is kept beside it as %s"), Taken, *OutAside) : MoveBack(Folder, Held, OutAside, Leaf, TEXT("it could not be put in place"));
	}
	if (Moved >= 0) close(Moved);
	return Why;
}
} // namespace McpProjectFileOpen
#endif
