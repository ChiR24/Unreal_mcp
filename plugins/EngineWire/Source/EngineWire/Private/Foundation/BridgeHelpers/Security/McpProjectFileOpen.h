#pragma once

// How the project-file writer reaches a file inside the project, shared by its write, read, replace and remove: never
// through a link put on the way after the resolver's check (POSIX: each folder opened inside the one before it, the
// file named inside the last; Windows: the path the system opened compared with the opened project folder), and a file
// told apart from another by its stamp. POSIX also moves a file aside and back within its folder: a rename takes the
// file at a name and a link puts one only where none is, so a file is checked where no other writer reaches it and
// nothing another writer put at the name is ever replaced.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include <atomic>

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace McpProjectFileOpen
{
inline const TCHAR* const LinkOnTheWay = TEXT("a link on the way leads somewhere else");
inline const TCHAR* const NotOpened = TEXT("it could not be opened for writing");
inline const TCHAR* const OtherFile = TEXT("the file there now is another writer's, not the one this call left or kept, and it is left as it is");
inline const TCHAR* const Taken = TEXT("a file was put there since it was checked, and it is left as it is");
inline const TCHAR* const Gone = TEXT("the file was removed since it was checked, and nothing was put there");
inline const TCHAR* const InUse = TEXT("another program has it open for writing, and it is left as it is");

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

// The file itself opened (a link at the end is opened as the link), and kept only where the path Windows opened is the
// path under the opened project folder. Share: what other opens may do meanwhile (without FILE_SHARE_WRITE no other
// writer opens it, and one that has it open fails this open). Null with bOutOfProject when it is outside; null alone
// when nothing could be opened (GetLastError says why).
inline HANDLE OpenInside(const FString& Root, const FString& Relative, DWORD Access, DWORD Share, bool& bOutOfProject)
{
	const FString RootOpened = OpenedFolder(Root);
	const HANDLE Handle = CreateFileW(*(Root + Relative), Access, Share, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	bOutOfProject = Handle != INVALID_HANDLE_VALUE && (RootOpened.IsEmpty() || !OpenedPath(Handle).Equals(RootOpened / Relative, ESearchCase::IgnoreCase));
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

// A name beside Leaf in its folder that no other writer uses: where a file is moved aside, or made before it is put.
inline FString BesideName(const FString& Leaf, const TCHAR* Kind)
{
	static std::atomic<uint32> Next{0};
	return FString::Printf(TEXT(".%s.%s-%u-%u"), *Leaf, Kind, uint32(FPlatformProcess::GetCurrentProcessId()), Next.fetch_add(1) + 1);
}

// The file at From put at To only where none is: a link, which never replaces a file, then From's name removed. A file
// system without hard links puts it by renaming, which replaces one put at To in that instant. False (errno EEXIST)
// when another file is at To: From then stays as it is.
inline bool PutWhereNone(int Folder, const FString& From, const FString& To)
{
	const FTCHARToUTF8 Source(*From), Target(*To);
	if (linkat(Folder, Source.Get(), Folder, Target.Get(), 0) == 0)
	{
		unlinkat(Folder, Source.Get(), 0); // the file stays at To under the link's name
		return true;
	}
	if (errno == EEXIST) return false;
	return (errno == EPERM || errno == EOPNOTSUPP || errno == EMLINK) && renameat(Folder, Source.Get(), Folder, Target.Get()) == 0;
}

// The file at Leaf moved aside within its folder, so no other writer reaches it while it is checked: OutAside names
// where it now is. False with Error ENOENT when nothing is at Leaf; a link or a folder there is never moved (EPERM).
inline bool MoveAside(int Folder, const FString& Leaf, FString& OutAside, int& Error)
{
	if (!StampIn(Folder, Leaf, Error).bValid)
	{
		Error = Error == ENOENT ? ENOENT : EPERM;
		return false;
	}
	OutAside = BesideName(Leaf, TEXT("mcp-aside"));
	const bool bMoved = renameat(Folder, TCHAR_TO_UTF8(*Leaf), Folder, TCHAR_TO_UTF8(*OutAside)) == 0;
	Error = bMoved ? 0 : errno;
	return bMoved;
}

// A file moved aside that is not this call's put back at Leaf: Why, and when another file was put at Leaf meanwhile,
// that the one moved aside stays beside it, and where.
inline FString MoveBack(int Folder, const FString& Aside, const FString& Leaf, const TCHAR* Why)
{
	if (PutWhereNone(Folder, Aside, Leaf)) return Why;
	return FString::Printf(TEXT("%s; another file was put there meanwhile, and the one that was there is kept beside it as %s"), Why, *Aside);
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
