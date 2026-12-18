#pragma once

// How the project-file writer reaches a file inside the project, shared by its write, read, replace and remove: never
// through a link put on the way after the resolver's check (POSIX: each folder opened inside the one before it, the
// file named inside the last; Windows: the path the system opened compared with the opened project folder), a file told
// apart from another by its stamp, and new bytes put in a file's place first given who may read and write it. How POSIX
// moves a file within its folder is in McpProjectFileMove.h. The names made beside a file (.<leaf, cut to fit>.mcp-swap-,
// -aside-, -kept-<process>-<n>) are this writer's own: another program never writes them (one that renames onto them
// could as well remove the file itself).

#include "CoreMinimal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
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
#if PLATFORM_LINUX
#include <sys/xattr.h>
#elif PLATFORM_APPLE
#include <sys/acl.h>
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
// Tests only, on the thread that sets it: called at the steps of a read, replace or remove (POSIX), with the name beside
// the file it acts on there, so a test acts as another program would: "read" (the bytes read, about to stamp the file
// again), "access" (the new file's owner and access list given, its mode next; the new file's name), "aside" (about to
// move the file there), "checked" (where no writer that opens it by its name reaches it and compared, about to be
// removed, or put in place where it was moved aside) and "removed" (just removed).
inline thread_local TFunction<void(const TCHAR* Step, const FString& Name)> BetweenSteps;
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
// A name holds at most 255 bytes, so Leaf is cut (at a whole character) where the whole would pass that.
inline FString BesideName(const FString& Leaf, const TCHAR* Kind)
{
	static std::atomic<uint32> Next{0};
	const FString Tail = FString::Printf(TEXT(".%s-%u-%u"), Kind, uint32(FPlatformProcess::GetCurrentProcessId()), Next.fetch_add(1) + 1);
	const FTCHARToUTF8 LeafBytes(*Leaf), TailBytes(*Tail);
	int32 Keep = FMath::Max(0, FMath::Min(LeafBytes.Length(), 255 - 1 - TailBytes.Length()));
	while (Keep > 0 && (uint8(LeafBytes.Get()[Keep]) & 0xC0) == 0x80) --Keep;
	const FUTF8ToTCHAR Kept(LeafBytes.Get(), Keep);
	return TEXT(".") + MCP_STRING_FROM_PTR_SIZE(Kept.Get(), Kept.Length()) + Tail;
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

// The new file open, before any byte is in it, closed to all but this user: an access list it took from its folder's
// default one goes (on Linux the mode set later would open its entries, on Apple they apply at once). False when it
// cannot be.
inline bool OwnOnly(int File)
{
#if PLATFORM_LINUX
	return fremovexattr(File, "system.posix_acl_access") == 0 || errno == ENODATA || errno == ENOTSUP;
#elif PLATFORM_APPLE
	const acl_t None = acl_init(0);
	const bool bCleared = None && (acl_set_fd_np(File, None, ACL_TYPE_EXTENDED) == 0 || errno == ENOTSUP);
	if (None) acl_free(None);
	return bCleared;
#else
	return true;
#endif
}

// Who may read and write a file: its owner, group and mode bits, and its access list where the file system keeps one
// (Linux: the list's bytes; Apple: its text, ending in a null).
struct FAccess
{
	uid_t Owner = 0;
	gid_t Group = 0;
	mode_t Mode = 0;
	TArray<uint8> List;
	bool operator==(const FAccess& Other) const { return Owner == Other.Owner && Group == Other.Group && Mode == Other.Mode && List == Other.List; }
};

// Who may read and write File now; false when that cannot be read.
inline bool ReadAccess(int File, FAccess& Out)
{
	struct stat Stat;
	if (fstat(File, &Stat) != 0) return false;
	Out.Owner = Stat.st_uid;
	Out.Group = Stat.st_gid;
	Out.Mode = Stat.st_mode & 07777;
	Out.List.Reset();
#if PLATFORM_LINUX
	const ssize_t Size = fgetxattr(File, "system.posix_acl_access", nullptr, 0);
	if (Size < 0) return errno == ENODATA || errno == ENOTSUP; // none beyond the mode bits
	Out.List.SetNumUninitialized(int32(Size));
	const ssize_t Got = fgetxattr(File, "system.posix_acl_access", Out.List.GetData(), Out.List.Num());
	Out.List.SetNum(int32(FMath::Max<ssize_t>(Got, 0)));
	return Got >= 0;
#elif PLATFORM_APPLE
	const acl_t Entries = acl_get_fd_np(File, ACL_TYPE_EXTENDED);
	if (!Entries) return errno == ENOENT || errno == ENOTSUP; // none beyond the mode bits
	ssize_t Length = 0;
	char* const Text = acl_to_text(Entries, &Length);
	if (Text) Out.List.Append(reinterpret_cast<const uint8*>(Text), int32(Length) + 1);
	if (Text) acl_free(Text);
	acl_free(Entries);
	return Text != nullptr;
#else
	return true;
#endif
}

// The new file To given the owner and group of the file held as From (when they differ), its mode and list left as
// they are: false when it cannot be.
inline bool KeepOwner(int From, int To)
{
	struct stat Was, Now;
	return fstat(From, &Was) == 0 && fstat(To, &Now) == 0 && ((Was.st_uid == Now.st_uid && Was.st_gid == Now.st_gid) || fchown(To, Was.st_uid, Was.st_gid) == 0);
}

// Who may read and write the file held as From (OutGiven: its owner and group, its access list where the file system
// keeps one, then its mode bits, all read once) given to the new file To (at the name At in its folder): nullptr, or
// why it could not be all of it. The list goes on before the mode, so To never lets anyone in that From does not: the
// mode alone would open the group's class to the list's mask, wider than a group entry the list keeps tighter. Read
// once From is out of its name, it is From's access as it was when it left the name, so none is carried over stale.
inline const TCHAR* KeepAccess(int From, int To, const FString& At, FAccess& OutGiven)
{
	const TCHAR* const Refused = TEXT("the new bytes could not be given the access the file there has, so it is left as it is");
	struct stat Now;
	if (!ReadAccess(From, OutGiven) || fstat(To, &Now) != 0) return Refused;
	if ((OutGiven.Owner != Now.st_uid || OutGiven.Group != Now.st_gid) && fchown(To, OutGiven.Owner, OutGiven.Group) != 0) return Refused;
#if PLATFORM_LINUX
	if (OutGiven.List.Num() > 0 && fsetxattr(To, "system.posix_acl_access", OutGiven.List.GetData(), size_t(OutGiven.List.Num()), 0) != 0) return Refused;
#elif PLATFORM_APPLE
	const acl_t Entries = OutGiven.List.Num() > 0 ? acl_from_text(reinterpret_cast<const char*>(OutGiven.List.GetData())) : nullptr;
	const bool bSet = OutGiven.List.Num() == 0 || (Entries && acl_set_fd_np(To, Entries, ACL_TYPE_EXTENDED) == 0);
	if (Entries) acl_free(Entries);
	if (!bSet) return Refused;
#endif
	Step(TEXT("access"), At);
	return fchmod(To, OutGiven.Mode) == 0 ? nullptr : Refused;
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
