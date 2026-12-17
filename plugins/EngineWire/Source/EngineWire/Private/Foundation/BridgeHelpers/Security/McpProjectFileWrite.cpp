#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "HAL/FileManager.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace
{
const TCHAR* const LinkOnTheWay = TEXT("a link on the way leads somewhere else");
const TCHAR* const NotOpened = TEXT("it could not be opened for writing");
const TCHAR* const OtherFile = TEXT("another file is there now, not the one that was made, and it is left as it is");
const TCHAR* const Taken = TEXT("a file was put there since it was checked, and it is left as it is");

#if PLATFORM_WINDOWS
// The path Windows opened, every link and junction on the way followed, with forward slashes; empty when unknown.
FString OpenedPath(HANDLE Handle)
{
	TCHAR Buffer[1024];
	const DWORD Length =
		GetFinalPathNameByHandleW(Handle, Buffer, static_cast<DWORD>(UE_ARRAY_COUNT(Buffer)), FILE_NAME_NORMALIZED);
	FString Path = Length > 0 && Length < UE_ARRAY_COUNT(Buffer) ? FString(Buffer) : FString();
	Path.ReplaceInline(TEXT("\\"), TEXT("/"));
	return Path;
}

FString OpenedFolder(const FString& Folder)
{
	const HANDLE Handle = CreateFileW(*Folder, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	if (Handle == INVALID_HANDLE_VALUE)
	{
		return FString();
	}
	const FString Path = OpenedPath(Handle);
	CloseHandle(Handle);
	return Path;
}

FMcpProjectFileStamp StampOf(HANDLE Handle);

// The project folder may itself sit behind a link, so the file is compared with the opened project folder plus the
// part under it, which must have none. ponytail: the folders are made by path, so a link swapped in between can leave
// an empty folder outside; the file is checked as opened and never lands there. bCreate: only where no file is.
const TCHAR* Write(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes, bool bCreate, FMcpProjectFileStamp& OutWritten)
{
	const FString File = Root + Relative;
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	const FString RootOpened = OpenedFolder(Root);
	const DWORD Disposition = bCreate ? DWORD(CREATE_NEW) : DWORD(OPEN_ALWAYS);
	const HANDLE Handle = CreateFileW(*File, GENERIC_WRITE | DELETE | FILE_WRITE_ATTRIBUTES | FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr,
		Disposition, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (Handle == INVALID_HANDLE_VALUE)
	{
		return bCreate && GetLastError() == ERROR_FILE_EXISTS ? Taken : NotOpened;
	}
	const bool bCreated = bCreate || GetLastError() != ERROR_ALREADY_EXISTS;
	if (RootOpened.IsEmpty() || !OpenedPath(Handle).Equals(RootOpened / Relative, ESearchCase::IgnoreCase))
	{
		FILE_DISPOSITION_INFO Remove = {1}; // the file this open made out there goes with the handle
		if (bCreated)
		{
			SetFileInformationByHandle(Handle, FileDispositionInfo, &Remove, static_cast<DWORD>(sizeof(Remove)));
		}
		CloseHandle(Handle);
		return LinkOnTheWay;
	}
	DWORD Written = 0;
	const DWORD Size = static_cast<DWORD>(Bytes.Num());
	const bool bWritten = SetEndOfFile(Handle) && WriteFile(Handle, Bytes.GetData(), Size, &Written, nullptr)
		&& Written == Size;
	// The file as this write leaves it, part written too, stamped through its own handle: its write time set through
	// that handle, which closing it then leaves as it is.
	FILETIME Now;
	GetSystemTimeAsFileTime(&Now);
	SetFileTime(Handle, nullptr, nullptr, &Now);
	OutWritten = StampOf(Handle);
	CloseHandle(Handle);
	return bWritten ? nullptr : TEXT("the write failed");
}

FMcpProjectFileStamp StampOf(HANDLE Handle)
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
// path under the opened project folder. Null with bOutOfProject when it is not; null alone when nothing could be opened.
HANDLE OpenInside(const FString& Root, const FString& Relative, DWORD Access, bool& bOutOfProject)
{
	const FString RootOpened = OpenedFolder(Root);
	const HANDLE Handle = CreateFileW(*(Root + Relative), Access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
		FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	bOutOfProject = Handle != INVALID_HANDLE_VALUE && (RootOpened.IsEmpty() || !OpenedPath(Handle).Equals(RootOpened / Relative, ESearchCase::IgnoreCase));
	if (bOutOfProject) CloseHandle(Handle);
	return Handle == INVALID_HANDLE_VALUE || bOutOfProject ? nullptr : Handle;
}

FMcpProjectFileStamp StampAt(const FString& Root, const FString& Relative)
{
	bool bOutOfProject = false;
	const HANDLE Handle = OpenInside(Root, Relative, FILE_READ_ATTRIBUTES, bOutOfProject);
	const FMcpProjectFileStamp Out = Handle ? StampOf(Handle) : FMcpProjectFileStamp();
	if (Handle) CloseHandle(Handle);
	return Out;
}

// The file removed through the handle that was compared, so what is removed is what was compared.
const TCHAR* RemoveIfMade(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Made)
{
	bool bOutOfProject = false;
	const HANDLE Handle = OpenInside(Root, Relative, DELETE | FILE_READ_ATTRIBUTES, bOutOfProject);
	const DWORD Error = GetLastError();
	if (!Handle) return bOutOfProject ? LinkOnTheWay : Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND ? nullptr : TEXT("it could not be opened");
	const bool bMade = StampOf(Handle) == Made;
	FILE_DISPOSITION_INFO Remove = {1};
	const bool bRemoved = bMade && SetFileInformationByHandle(Handle, FileDispositionInfo, &Remove, static_cast<DWORD>(sizeof(Remove)));
	CloseHandle(Handle);
	return !bMade ? OtherFile : bRemoved ? nullptr : TEXT("it could not be removed");
}
#else
// The folder holding the last of Names: each folder opened (made first with bMake) inside the one before it without
// following a link, so a link put there after the resolver's check fails the open instead of leading elsewhere. -1 with
// Error (errno) when one cannot be.
int OpenFolderOf(const FString& Root, const TArray<FString>& Names, bool bMake, int& Error)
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

FMcpProjectFileStamp StampOf(const struct stat& Stat)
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

FMcpProjectFileStamp StampAt(const FString& Root, const FString& Relative)
{
	TArray<FString> Names;
	Relative.ParseIntoArray(Names, TEXT("/"), true);
	int Error = 0;
	const int Folder = Names.Num() ? OpenFolderOf(Root, Names, false, Error) : -1;
	struct stat Stat;
	const bool bThere = Folder >= 0 && fstatat(Folder, TCHAR_TO_UTF8(*Names.Last()), &Stat, AT_SYMLINK_NOFOLLOW) == 0;
	if (Folder >= 0) close(Folder);
	return bThere ? StampOf(Stat) : FMcpProjectFileStamp();
}

// Compared and removed inside the one folder opened without links, so no link can turn the removal elsewhere.
const TCHAR* RemoveIfMade(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Made)
{
	TArray<FString> Names;
	Relative.ParseIntoArray(Names, TEXT("/"), true);
	int Error = 0;
	const int Folder = Names.Num() ? OpenFolderOf(Root, Names, false, Error) : -1;
	if (Folder < 0) return Error == ENOENT ? nullptr : Error == ELOOP || Error == ENOTDIR ? LinkOnTheWay : TEXT("it could not be opened");
	const FTCHARToUTF8 Leaf(*Names.Last());
	struct stat Stat;
	const TCHAR* Why = fstatat(Folder, Leaf.Get(), &Stat, AT_SYMLINK_NOFOLLOW) != 0 ? (errno == ENOENT ? nullptr : TEXT("it could not be opened"))
		: !(StampOf(Stat) == Made)                                       ? OtherFile
		: unlinkat(Folder, Leaf.Get(), 0) != 0 && errno != ENOENT        ? TEXT("it could not be removed")
																		   : nullptr;
	close(Folder);
	return Why;
}

// bCreate: only where no file is (O_EXCL: one there by then, a link too, is refused).
const TCHAR* Write(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes, bool bCreate, FMcpProjectFileStamp& OutWritten)
{
	TArray<FString> Names;
	Relative.ParseIntoArray(Names, TEXT("/"), true);
	if (Names.Num() == 0)
	{
		return NotOpened;
	}
	int Error = 0;
	const int Folder = OpenFolderOf(Root, Names, true, Error);
	int File = -1;
	if (Folder >= 0)
	{
		File = openat(Folder, TCHAR_TO_UTF8(*Names.Last()), O_WRONLY | O_CREAT | (bCreate ? O_EXCL : O_TRUNC) | O_NOFOLLOW | O_CLOEXEC, 0664);
		Error = File < 0 ? errno : 0;
		close(Folder);
	}
	if (File < 0)
	{
		return bCreate && Error == EEXIST ? Taken : Error == ELOOP || Error == ENOTDIR ? LinkOnTheWay : NotOpened;
	}
	const uint8* Next = Bytes.GetData();
	int64 Left = Bytes.Num();
	while (Left > 0)
	{
		const ssize_t Wrote = write(File, Next, Left);
		if (Wrote <= 0)
		{
			break;
		}
		Next += Wrote;
		Left -= Wrote;
	}
	// The file as this write leaves it, part written too, stamped through the descriptor that wrote it.
	struct stat Stat;
	if (fstat(File, &Stat) == 0) OutWritten = StampOf(Stat);
	close(File);
	return Left == 0 ? nullptr : TEXT("the write failed");
}
#endif

// The part of AbsolutePath under the project, as the opened file's path spells it (ProjectDir() / "/Saved/x" doubles
// a slash); empty when it is not inside the project.
FString UnderProject(const FString& AbsolutePath, const FString& Root)
{
	FString File = FPaths::ConvertRelativePathToFull(AbsolutePath);
	FPaths::NormalizeFilename(File);
	FString Relative = File.StartsWith(Root, McpFileNameCase) ? File.RightChop(Root.Len()) : FString();
	while (Relative.ReplaceInline(TEXT("//"), TEXT("/")) > 0) continue;
	Relative.RemoveFromStart(TEXT("/"));
	return Relative;
}
const TCHAR* const NotInProject = TEXT("it is not a file inside the project");
} // namespace

bool McpWriteProjectFileStamped(const FString& AbsolutePath, TArrayView<const uint8> Bytes, bool bCreate, FMcpProjectFileStamp& OutWritten, FString& OutError)
{
	OutWritten = FMcpProjectFileStamp();
	const FString Root = McpProjectRootDir();
	const FString Relative = UnderProject(AbsolutePath, Root);
	const TCHAR* Why = Relative.IsEmpty() ? NotInProject : Write(Root, Relative, Bytes, bCreate, OutWritten);
	if (Why)
	{
		OutError = FString::Printf(TEXT("'%s' was not written: %s."), *AbsolutePath, Why);
	}
	return Why == nullptr;
}

bool McpWriteProjectFile(const FString& AbsolutePath, TArrayView<const uint8> Bytes, FString& OutError)
{
	FMcpProjectFileStamp Written;
	return McpWriteProjectFileStamped(AbsolutePath, Bytes, false, Written, OutError);
}

FMcpProjectFileStamp McpStampProjectFile(const FString& AbsolutePath)
{
	const FString Root = McpProjectRootDir();
	const FString Relative = UnderProject(AbsolutePath, Root);
	return Relative.IsEmpty() ? FMcpProjectFileStamp() : StampAt(Root, Relative);
}

bool McpRemoveProjectFile(const FString& AbsolutePath, const FMcpProjectFileStamp& Made, FString& OutError)
{
	const FString Root = McpProjectRootDir();
	const FString Relative = UnderProject(AbsolutePath, Root);
	const TCHAR* Why = Relative.IsEmpty() ? NotInProject : RemoveIfMade(Root, Relative, Made);
	if (Why) OutError = FString::Printf(TEXT("'%s' was not removed: %s."), *AbsolutePath, Why);
	return Why == nullptr;
}

bool McpWriteProjectText(const FString& AbsolutePath, const FString& Text, FString& OutError)
{
	const FTCHARToUTF8 Utf8(*Text, Text.Len());
	return McpWriteProjectFile(AbsolutePath,
		TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()), OutError);
}
