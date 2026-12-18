#pragma once

// How the project-file writer reaches a file inside the project, shared by its write, read, replace and remove: never
// through a link put on the way after the resolver's check (POSIX: each folder opened inside the one before it, the
// file named inside the last; Windows: the path the system opened compared with the opened project folder), and a file
// told apart from another by its stamp. POSIX also moves a file aside and back within its folder, each move one step
// that never replaces a file (renameat2 RENAME_NOREPLACE, renameatx_np RENAME_EXCL), so a file is checked where no
// writer that opens it by its name reaches it, through a descriptor held on it, and nothing another writer put at a
// name is ever replaced; new bytes put in a file's place first get who may read and write it. The names made beside a
// file (.<leaf>.mcp-aside-, -gone-, -new-, -kept-<process>-<n>; a leaf too long for that, or ending as such a mark,
// cut and marked with a hash of the whole) are this writer's own: another program never writes them (one that renames onto them could as well
// remove the file itself).

#include "CoreMinimal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileContent.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include <atomic>

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#if PLATFORM_LINUX
#include <sys/syscall.h>
#endif
#endif

namespace McpProjectFileOpen
{
inline const TCHAR* const LinkOnTheWay = TEXT("a link on the way leads somewhere else");
inline const TCHAR* const NotOpened = TEXT("it could not be opened for writing");
inline const TCHAR* const OtherFile = TEXT("the file there now is another writer's, not the one this call left or kept, and it is left as it is");
inline const TCHAR* const Taken = TEXT("a file was put there since it was checked, and it is left as it is");
inline const TCHAR* const Gone = TEXT("the file was removed since it was checked, and nothing was put there");
inline const TCHAR* const InUse = TEXT("another program has it open for writing, and it is left as it is");

#if WITH_DEV_AUTOMATION_TESTS
// Tests only: called at the steps of a read, replace or remove (POSIX), with the name beside the file it acts on there,
// so a test acts as another program would: "read" (the bytes read, about to stamp the file again), "aside" (about to
// move the file there), "access" (the new file's owner and access list given, its mode next; the new file's name),
// "checked" (moved there and compared, about to be put in place or removed), "put" (just put at the name), "removed"
// (just removed), "staged" (a first file's bytes written beside the name, about to be put there), "found" (a put-back
// found what a stopped replace left aside, about to put it back; its name) and "sampled" (the mode of the file there
// read between two reads of its access list, before the second; the new file's name).
inline TFunction<void(const TCHAR* Step, const FString& Name)> BetweenSteps;
#endif
inline void Step(const TCHAR* Name, const FString& At)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (BetweenSteps) BetweenSteps(Name, At);
#endif
}

#if PLATFORM_WINDOWS
// The path Windows opened, every link and junction on the way followed, with forward slashes; empty when unknown.
inline FString OpenedPath(HANDLE Handle)
{
	TCHAR Buffer[1024];
	const DWORD Length = GetFinalPathNameByHandleW(Handle, Buffer, static_cast<DWORD>(UE_ARRAY_COUNT(Buffer)), FILE_NAME_NORMALIZED);
	FString Path = Length > 0 && Length < UE_ARRAY_COUNT(Buffer) ? FString(Buffer) : FString();
	Path.ReplaceInline(TEXT("\\"), TEXT("/"));
	return Path;
}

inline FString OpenedFolder(const FString& Folder)
{
	const HANDLE Handle = CreateFileW(*Folder, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
		FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	if (Handle == INVALID_HANDLE_VALUE) return FString();
	const FString Path = OpenedPath(Handle);
	CloseHandle(Handle);
	return Path;
}

inline FMcpProjectFileStamp StampOf(HANDLE Handle)
{
	FMcpProjectFileStamp Out;
	BY_HANDLE_FILE_INFORMATION Info;
	if (GetFileInformationByHandle(Handle, &Info) && !(Info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
	{
		Out.bValid = true;
		Out.Volume = Info.dwVolumeSerialNumber;
		Out.Index = (uint64(Info.nFileIndexHigh) << 32) | Info.nFileIndexLow;
		Out.Size = int64((uint64(Info.nFileSizeHigh) << 32) | Info.nFileSizeLow);
		Out.Modified = int64((uint64(Info.ftLastWriteTime.dwHighDateTime) << 32) | Info.ftLastWriteTime.dwLowDateTime);
	}
	return Out;
}

// Whether the path Windows opened through Handle is Relative under the opened project folder RootOpened: the folder's
// own part exactly as Windows gives it (a sibling that differs from it only in case, in a folder that tells case
// apart, is outside), the part under it in any case.
inline bool OpenedUnder(HANDLE Handle, const FString& RootOpened, const FString& Relative)
{
	const FString Opened = OpenedPath(Handle), Prefix = RootOpened.EndsWith(TEXT("/")) ? RootOpened : RootOpened + TEXT("/");
	return !RootOpened.IsEmpty() && Opened.StartsWith(Prefix, ESearchCase::CaseSensitive) && Opened.Equals(RootOpened / Relative, ESearchCase::IgnoreCase);
}

// Whether the file open through Handle (with read access) is the one Expected stamps, its bytes too where Expected
// carries their SHA-1.
inline bool IsExpected(HANDLE Handle, const FMcpProjectFileStamp& Expected)
{
	FMcpProjectFileStamp Now = StampOf(Handle);
	if (!(Now == Expected) || !Expected.bHashed) return Now == Expected;
	Now.bHashed = HashRead(Now.Size, [Handle](uint8* Into, int64 At, int32 Want) -> int64
	{
		OVERLAPPED From = {};
		From.Offset = DWORD(uint64(At));
		From.OffsetHigh = DWORD(uint64(At) >> 32);
		DWORD Got = 0;
		return ReadFile(Handle, Into, DWORD(Want), &Got, &From) ? int64(Got) : -1;
	}, Now.Content);
	return Now.bHashed && Now == Expected;
}

// The file itself opened (a link at the end is opened as the link), and kept only where the path Windows opened is the
// path under the opened project folder. Share: what other opens may do meanwhile (without FILE_SHARE_WRITE no other
// writer opens it, and one that has it open fails this open). Null with bOutOfProject when it is outside; null alone
// when nothing could be opened (GetLastError says why).
inline HANDLE OpenInside(const FString& Root, const FString& Relative, DWORD Access, DWORD Share, bool& bOutOfProject)
{
	const FString RootOpened = OpenedFolder(Root);
	const HANDLE Handle = CreateFileW(*(Root + Relative), Access, Share, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	bOutOfProject = Handle != INVALID_HANDLE_VALUE && !OpenedUnder(Handle, RootOpened, Relative);
	if (bOutOfProject) CloseHandle(Handle);
	return Handle == INVALID_HANDLE_VALUE || bOutOfProject ? nullptr : Handle;
}

// Why an open of an existing file failed, as the callers word it.
inline const TCHAR* OpenRefusal(bool bOutOfProject, DWORD Error)
{
	return bOutOfProject ? LinkOnTheWay : Error == ERROR_SHARING_VIOLATION ? InUse : TEXT("it could not be opened");
}
#else
// The folder holding the last of Names: each folder opened (made first with bMake) inside the one before it without
// following a link, so a link put there after the resolver's check fails the open instead of leading elsewhere. -1 with
// Error (errno) when one cannot be.
inline int OpenFolderOf(const FString& Root, const TArray<FString>& Names, bool bMake, int& Error)
{
	int Folder = open(TCHAR_TO_UTF8(*Root), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	Error = Folder < 0 ? errno : 0;
	for (int32 Index = 0; Folder >= 0 && Index + 1 < Names.Num(); ++Index)
	{
		if (bMake) mkdirat(Folder, TCHAR_TO_UTF8(*Names[Index]), 0775); // there already is fine; a link there fails the open
		const int Inner = openat(Folder, TCHAR_TO_UTF8(*Names[Index]), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		Error = Inner < 0 ? errno : 0;
		close(Folder);
		Folder = Inner;
	}
	return Folder;
}

// The folder of Relative (under Root) opened as OpenFolderOf opens it, and the file's name in it.
inline int FolderFor(const FString& Root, const FString& Relative, bool bMake, FString& OutLeaf, int& Error)
{
	TArray<FString> Names;
	Relative.ParseIntoArray(Names, TEXT("/"), true);
	Error = ENOENT;
	if (Names.Num() == 0) return -1;
	OutLeaf = Names.Last();
	return OpenFolderOf(Root, Names, bMake, Error);
}

inline const TCHAR* FolderRefusal(int Error)
{
	return Error == ELOOP || Error == ENOTDIR ? LinkOnTheWay : TEXT("it could not be opened");
}

inline FMcpProjectFileStamp StampOf(const struct stat& Stat)
{
	FMcpProjectFileStamp Out;
	if (S_ISREG(Stat.st_mode))
	{
		Out.bValid = true;
		Out.Volume = uint64(Stat.st_dev);
		Out.Index = uint64(Stat.st_ino);
		Out.Size = int64(Stat.st_size);
#if PLATFORM_APPLE
		Out.Modified = int64(Stat.st_mtimespec.tv_sec) * 1000000000 + Stat.st_mtimespec.tv_nsec;
#else
		Out.Modified = int64(Stat.st_mtim.tv_sec) * 1000000000 + Stat.st_mtim.tv_nsec;
#endif
	}
	return Out;
}

// The stamp of Name in Folder, a link there not followed (and not a plain file, so unset). ENOENT in Error when none.
inline FMcpProjectFileStamp StampIn(int Folder, const FString& Name, int& Error)
{
	struct stat Stat;
	const bool bThere = fstatat(Folder, TCHAR_TO_UTF8(*Name), &Stat, AT_SYMLINK_NOFOLLOW) == 0;
	Error = bThere ? 0 : errno;
	return bThere ? StampOf(Stat) : FMcpProjectFileStamp();
}

// The name beside Leaf that ends in Tail: "." + Leaf + Tail, or where that would pass the 255 bytes a name holds, Leaf
// cut (at a whole character) and marked with "~" and 16 hex digits of the SHA-1 of the whole Leaf, so two long leaves
// that share what is kept of them never share a name beside them. A Leaf that itself ends as such a mark does is
// marked too, so a whole leaf's name never is a cut leaf's.
inline FString BesideWith(const FString& Leaf, const FString& Tail)
{
	const FTCHARToUTF8 LeafBytes(*Leaf), TailBytes(*Tail);
	bool bEndsMarked = Leaf.Len() >= 17 && Leaf[Leaf.Len() - 17] == TEXT('~');
	for (int32 Index = Leaf.Len() - 16; bEndsMarked && Index < Leaf.Len(); ++Index) bEndsMarked = FChar::IsHexDigit(Leaf[Index]);
	if (!bEndsMarked && 1 + LeafBytes.Length() + TailBytes.Length() <= 255) return TEXT(".") + Leaf + Tail;
	uint8 Digest[20];
	FSHA1::HashBuffer(LeafBytes.Get(), uint32(LeafBytes.Length()), Digest);
	uint64 Whole = 0;
	for (int32 Index = 0; Index < 8; ++Index) Whole = (Whole << 8) | Digest[Index];
	const FString Mark = FString::Printf(TEXT("~%016llx"), static_cast<unsigned long long>(Whole));
	int32 Keep = FMath::Max(0, FMath::Min(LeafBytes.Length(), 255 - 1 - Mark.Len() - TailBytes.Length()));
	while (Keep > 0 && (uint8(LeafBytes.Get()[Keep]) & 0xC0) == 0x80) --Keep;
	const FUTF8ToTCHAR Kept(LeafBytes.Get(), Keep);
	return TEXT(".") + MCP_STRING_FROM_PTR_SIZE(Kept.Get(), Kept.Length()) + Mark + Tail;
}

// A name beside Leaf in its folder that no other writer uses (".<Kind>-<process>-<n>" after Leaf): where a file is
// moved aside, or made before it is put.
inline FString BesideName(const FString& Leaf, const TCHAR* Kind)
{
	static std::atomic<uint32> Next{0};
	return BesideWith(Leaf, FString::Printf(TEXT(".%s-%u-%u"), Kind, uint32(FPlatformProcess::GetCurrentProcessId()), Next.fetch_add(1) + 1));
}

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

// All of Bytes written to File from where it stands.
inline bool WriteAll(int File, TArrayView<const uint8> Bytes)
{
	const uint8* Next = Bytes.GetData();
	int64 Left = Bytes.Num();
	while (Left > 0)
	{
		const ssize_t Wrote = write(File, Next, Left);
		if (Wrote <= 0) return false;
		Next += Wrote;
		Left -= Wrote;
	}
	return true;
}

// The file at Leaf moved aside within its folder to a name of Kind no file has (a replace's "mcp-aside", a remove's
// "mcp-gone"; Step "aside"), where no writer that opens it by its name reaches it, and opened there: OutHeld (-1 when
// it could not be) is what the checks go through, so they compare the file itself, not whatever has the name then.
// False with Error ENOENT when nothing is at Leaf; a link or a folder there is never moved (EPERM).
inline bool MoveAside(int Folder, const FString& Leaf, const TCHAR* Kind, FString& OutAside, int& OutHeld, int& Error)
{
	OutHeld = -1;
	if (!StampIn(Folder, Leaf, Error).bValid)
	{
		Error = Error == ENOENT ? ENOENT : EPERM;
		return false;
	}
	OutAside = BesideName(Leaf, Kind);
	Step(TEXT("aside"), OutAside);
	const bool bMoved = MoveWhereNone(Folder, Leaf, OutAside);
	Error = bMoved ? 0 : errno;
	if (bMoved) OutHeld = openat(Folder, TCHAR_TO_UTF8(*OutAside), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	return bMoved;
}

// Why the file held open is not Expected, compared through its descriptor, its bytes read through it too where
// Expected carries their SHA-1 (nullptr when it is).
inline const TCHAR* NotExpected(int Held, const FMcpProjectFileStamp& Expected)
{
	struct stat Stat;
	if (Held < 0 || fstat(Held, &Stat) != 0) return TEXT("it could not be opened to be checked, and it is left as it is");
	FMcpProjectFileStamp Now = StampOf(Stat);
	if (!(Now == Expected) || !Expected.bHashed) return Now == Expected ? nullptr : OtherFile;
	Now.bHashed = HashRead(Now.Size, [Held](uint8* Into, int64 At, int32 Want) { return int64(pread(Held, Into, size_t(Want), off_t(At))); }, Now.Content);
	return !Now.bHashed ? TEXT("it could not be read to be checked, and it is left as it is") : Now == Expected ? nullptr : OtherFile;
}

// Whether Name in Folder still names the file held as Held (its device and inode), so a file another program put at a
// name this step moved a file to is never moved or removed for it. One put there between this check and the move or
// removal right after it is not seen: no POSIX call moves or removes a name only while it names a given file.
inline bool StillAt(int Folder, const FString& Name, int Held)
{
	struct stat At, Was;
	return fstatat(Folder, TCHAR_TO_UTF8(*Name), &At, AT_SYMLINK_NOFOLLOW) == 0 && fstat(Held, &Was) == 0 && At.st_dev == Was.st_dev && At.st_ino == Was.st_ino;
}

// What a step says when the name it moved a file aside to names another program's file now, left as it is.
inline FString AsideTaken(const FString& Aside)
{
	return FString::Printf(TEXT("another program put a file at %s, where it was moved aside, and that file is left as it is"), *Aside);
}

// A file moved aside (held open as Held, or -1 when it could not be opened there) put back at Leaf: Why, and when
// another file was put at Leaf meanwhile, that the one moved aside stays beside it, and where.
inline FString MoveBack(int Folder, int Held, const FString& Aside, const FString& Leaf, const TCHAR* Why)
{
	if (Held >= 0 && !StillAt(Folder, Aside, Held)) return FString::Printf(TEXT("%s; %s"), Why, *AsideTaken(Aside));
	if (MoveWhereNone(Folder, Aside, Leaf)) return Why;
	return FString::Printf(TEXT("%s; %s, so it is kept beside it as %s"), Why, errno == EEXIST ? TEXT("another file was put there meanwhile") : TEXT("it could not be put back"), *Aside);
}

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

// The new file (stamped New, at Made) put at Leaf only where none is, once the file that was there (Held) is checked
// at Aside; OutPut: it was moved. The name is compared with New right after the move (Step "put") and again once the
// file that was there is removed, so a file another program put or wrote at the name meanwhile, or put at Made before
// the move, is reported and left as it is (the file that was there then kept beside it, named, while it is aside).
inline FString PutWhereNone(int Folder, const FString& Made, const FString& Leaf, const FString& Aside, int Held, const FMcpProjectFileStamp& Expected, const FMcpProjectFileStamp& New, bool& OutPut)
{
	OutPut = MoveWhereNone(Folder, Made, Leaf);
	if (!OutPut) return errno == EEXIST ? FString::Printf(TEXT("%s; the one that was there is kept beside it as %s"), Taken, *Aside) : MoveBack(Folder, Held, Aside, Leaf, TEXT("it could not be put in place"));
	Step(TEXT("put"), Leaf);
	const TCHAR* const Changed = TEXT("another program changed what is at the name as the new bytes were put there, and it is left as it is");
	int Error = 0;
	if (!(StampIn(Folder, Leaf, Error) == New)) return FString::Printf(TEXT("%s; the file that was there is kept beside it as %s"), Changed, *Aside);
	const FString Why = RemoveAside(Folder, Leaf, Aside, Held, Expected, false);
	if (!Why.IsEmpty()) return TEXT("the new bytes are in place, but ") + Why;
	return StampIn(Folder, Leaf, Error) == New ? FString() : FString(Changed);
}
#endif

// The part of AbsolutePath under the project, as the opened file's path spells it (ProjectDir() / "/Saved/x" doubles
// a slash); empty when it is not inside the project.
inline FString UnderProject(const FString& AbsolutePath, const FString& Root)
{
	FString File = FPaths::ConvertRelativePathToFull(AbsolutePath);
	FPaths::NormalizeFilename(File);
	FString Relative = File.StartsWith(Root, McpFileNameCase) ? File.RightChop(Root.Len()) : FString();
	while (Relative.ReplaceInline(TEXT("//"), TEXT("/")) > 0) continue;
	Relative.RemoveFromStart(TEXT("/"));
	return Relative;
}
inline const TCHAR* const NotInProject = TEXT("it is not a file inside the project");
} // namespace McpProjectFileOpen
