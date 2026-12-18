#pragma once

// The last steps of a replace or remove (POSIX), once the file at the name is moved aside and checked: the new file
// put at the name, the file aside removed, and a remove whole.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileOpen.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileLock.h"

#if !PLATFORM_WINDOWS
namespace McpProjectFileOpen
{
// The file moved aside (Aside, held open as Held) removed while it is still Expected and still at Aside: a program that
// had it open before it was moved can still write it, so it is compared again right before it goes (changed: put back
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

// The new file (stamped New, named as the leaf in its own folder Staged: FStagedFile) put at Leaf only where none is,
// once the file that was there (Held) is checked at Aside; OutPut: it was moved. The name is compared with New right
// after the move (Step "put") and again once the file that was there is removed, so a file another program put or
// wrote at the name meanwhile, or put where the new file was before the move, is reported and left as it is (the file
// that was there then kept beside it, named, while it is aside).
inline FString PutWhereNone(int Folder, int Staged, const FString& Leaf, const FString& Aside, int Held, const FMcpProjectFileStamp& Expected, const FMcpProjectFileStamp& New, bool& OutPut)
{
	OutPut = MoveWhereNone(Staged, Leaf, Leaf, Folder);
	if (!OutPut) return errno == EEXIST ? FString::Printf(TEXT("%s; the one that was there is kept beside it as %s"), Taken, *Aside) : MoveBack(Folder, Held, Aside, Leaf, TEXT("it could not be put in place"));
	Step(TEXT("put"), Leaf);
	const TCHAR* const Changed = TEXT("another program changed what is at the name as the new bytes were put there, and it is left as it is");
	int Error = 0;
	if (!(StampIn(Folder, Leaf, Error) == New)) return FString::Printf(TEXT("%s; the file that was there is kept beside it as %s"), Changed, *Aside);
	const FString Why = RemoveAside(Folder, Leaf, Aside, Held, Expected, false);
	if (!Why.IsEmpty()) return TEXT("the new bytes are in place, but ") + Why;
	return StampIn(Folder, Leaf, Error) == New ? FString() : FString(Changed);
}

// Moved aside first, where no writer that opens it by its name reaches it, compared there through a descriptor held on
// it, and only then removed; a file that is not the one made goes back (and stays beside it when another was put at
// the name meanwhile), and what a program that had it open writes as it goes is kept beside it. With the folder locked
// (LockFolder), as a replace is.
inline FString RemoveIfMade(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Made)
{
	FString Leaf, Aside, Why;
	int Error = 0, Held = -1;
	bool bLocked = false;
	const int Folder = FolderFor(Root, Relative, false, Leaf, Error);
	if (Folder < 0) return Error == ENOENT ? TEXT("") : FolderRefusal(Error);
	if (const TCHAR* Waited = LockFolder(Folder, bLocked)) Why = Waited;
	else if (!MoveAside(Folder, Leaf, TEXT("mcp-gone"), 0, Aside, Held, Error)) Why = Error == ENOENT ? TEXT("") : Error == EPERM ? OtherFile : TEXT("it could not be moved aside to be checked");
	else if (const TCHAR* Other = NotExpected(Held, Made)) Why = MoveBack(Folder, Held, Aside, Leaf, Other);
	else
	{
		Step(TEXT("checked"), Aside);
		Why = RemoveAside(Folder, Leaf, Aside, Held, Made, true);
	}
	if (Held >= 0) close(Held);
	close(Folder);
	return Why;
}
} // namespace McpProjectFileOpen
#endif
