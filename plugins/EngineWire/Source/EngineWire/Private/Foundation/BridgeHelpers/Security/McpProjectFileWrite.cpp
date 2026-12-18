#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#include "Foundation/BridgeHelpers/Security/McpProjectFileOpen.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileAccess.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileCreate.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileLeftAside.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileLock.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "HAL/FileManager.h"
#include "Misc/ScopeExit.h"

namespace McpProjectFileOpen
{
namespace
{
#if PLATFORM_WINDOWS
// Bytes written over the open file from its start, its write time set through the handle, which closing it then
// leaves as it is, and the file as this write leaves it (part written too) stamped through that handle. bMade: the
// file was made by this open and set to go with the handle, and stays only once all of it is written (unstamped else).
const TCHAR* WriteThrough(HANDLE Handle, TArrayView<const uint8> Bytes, bool bMade, FMcpProjectFileStamp& OutWritten)
{
	LARGE_INTEGER Start = {};
	DWORD Written = 0;
	const DWORD Size = static_cast<DWORD>(Bytes.Num());
	const bool bWritten = SetFilePointerEx(Handle, Start, nullptr, FILE_BEGIN) && SetEndOfFile(Handle) &&
		WriteFile(Handle, Bytes.GetData(), Size, &Written, nullptr) && Written == Size;
	FILE_DISPOSITION_INFO Keep = {0};
	const bool bKept = !bMade || (bWritten && SetFileInformationByHandle(Handle, FileDispositionInfo, &Keep, static_cast<DWORD>(sizeof(Keep))));
	FILETIME Now;
	GetSystemTimeAsFileTime(&Now);
	SetFileTime(Handle, nullptr, nullptr, &Now);
	OutWritten = !bKept ? FMcpProjectFileStamp() : bWritten ? WithContent(StampOf(Handle), Bytes) : StampOf(Handle);
	CloseHandle(Handle);
	return bWritten && bKept ? nullptr : TEXT("the write failed");
}

// The project folder may itself sit behind a link, so the file is compared with the opened project folder plus the
// part under it, which must have none. ponytail: the folders are made by path, so a link swapped in between can leave
// an empty folder outside; the file is checked as opened and never lands there. bCreate: only where no file is, opened
// for no other program meanwhile and set to go with the handle until all of it is written, so no reader sees part of
// it and a failed or stopped write leaves nothing at the name; where it cannot be set to go, nothing is written to it.
const TCHAR* WriteNew(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes, bool bCreate, FMcpProjectFileStamp& OutWritten)
{
	const FString File = Root + Relative;
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	const FString RootOpened = OpenedFolder(Root);
	const DWORD Disposition = bCreate ? DWORD(CREATE_NEW) : DWORD(OPEN_ALWAYS);
	const HANDLE Handle = CreateFileW(*File, GENERIC_WRITE | DELETE | FILE_WRITE_ATTRIBUTES | FILE_READ_ATTRIBUTES, bCreate ? DWORD(0) : DWORD(FILE_SHARE_READ),
		nullptr, Disposition, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (Handle == INVALID_HANDLE_VALUE) return bCreate && GetLastError() == ERROR_FILE_EXISTS ? Taken : NotOpened;
	const bool bCreated = bCreate || GetLastError() != ERROR_ALREADY_EXISTS, bInside = OpenedUnder(Handle, RootOpened, Relative);
	FILE_DISPOSITION_INFO Remove = {1}; // the file this open made goes with the handle: out there, or until it is all written
	const bool bPending = bCreated && (bCreate || !bInside) && !(bInside && CannotPlace()) && SetFileInformationByHandle(Handle, FileDispositionInfo, &Remove, static_cast<DWORD>(sizeof(Remove)));
	if (bInside && !(bCreate && !bPending)) return WriteThrough(Handle, Bytes, bPending, OutWritten);
	CloseHandle(Handle);
	return bInside ? NoPending : LinkOnTheWay;
}

FMcpProjectFileStamp StampAt(const FString& Root, const FString& Relative)
{
	bool bOutOfProject = false;
	const HANDLE Handle = OpenInside(Root, Relative, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, bOutOfProject);
	const FMcpProjectFileStamp Out = Handle ? StampOf(Handle) : FMcpProjectFileStamp();
	if (Handle) CloseHandle(Handle);
	return Out;
}

bool Absent(DWORD Error) { return Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND; }

// Read with no other writer allowed meanwhile, so the bytes are the file the stamp names.
FString ReadAt(const FString& Root, const FString& Relative, int64 MaxBytes, TArray<uint8>& OutBytes, FMcpProjectFileStamp& OutStamp)
{
	bool bOutOfProject = false;
	const HANDLE Handle = OpenInside(Root, Relative, GENERIC_READ, FILE_SHARE_READ, bOutOfProject);
	const DWORD Error = GetLastError();
	if (!Handle) return bOutOfProject || !Absent(Error) ? OpenRefusal(bOutOfProject, Error) : TEXT("");
	OutStamp = StampOf(Handle);
	const int64 Want = MaxBytes > 0 ? FMath::Min(MaxBytes, OutStamp.Size) : OutStamp.Size;
	DWORD Read = 0;
	bool bRead = OutStamp.bValid && Want <= MAX_int32;
	if (bRead) OutBytes.SetNumUninitialized(int32(Want));
	bRead = bRead && ReadFile(Handle, OutBytes.GetData(), DWORD(Want), &Read, nullptr) && int64(Read) == Want;
	if (bRead) OutStamp = WithContent(OutStamp, OutBytes);
	CloseHandle(Handle);
	return bRead ? TEXT("") : TEXT("it could not be read whole");
}

// Compared and written through one handle that lets no other program write, rename or remove the file meanwhile.
FString ReplaceAt(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected, FMcpProjectFileStamp& OutWritten)
{
	if (!Expected.bValid) return WriteNew(Root, Relative, Bytes, true, OutWritten);
	bool bOutOfProject = false;
	const HANDLE Handle = OpenInside(Root, Relative, GENERIC_READ | GENERIC_WRITE | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, bOutOfProject);
	const DWORD Error = GetLastError();
	if (!Handle) return bOutOfProject || !Absent(Error) ? OpenRefusal(bOutOfProject, Error) : Gone;
	if (!IsExpected(Handle, Expected))
	{
		CloseHandle(Handle);
		return OtherFile;
	}
	const TCHAR* Why = WriteThrough(Handle, Bytes, false, OutWritten);
	return Why ? Why : TEXT("");
}

// Compared and removed through one handle that lets no other program write the file meanwhile.
FString RemoveIfMade(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Made)
{
	bool bOutOfProject = false;
	const HANDLE Handle = OpenInside(Root, Relative, DELETE | FILE_READ_ATTRIBUTES | FILE_READ_DATA, FILE_SHARE_READ, bOutOfProject);
	const DWORD Error = GetLastError();
	if (!Handle) return bOutOfProject || !Absent(Error) ? OpenRefusal(bOutOfProject, Error) : TEXT("");
	const bool bMade = IsExpected(Handle, Made);
	FILE_DISPOSITION_INFO Remove = {1};
	const bool bRemoved = bMade && SetFileInformationByHandle(Handle, FileDispositionInfo, &Remove, static_cast<DWORD>(sizeof(Remove)));
	CloseHandle(Handle);
	return !bMade ? OtherFile : bRemoved ? TEXT("") : TEXT("it could not be removed");
}
#else
// bCreate: only where no file is, staged first (CreateStaged; refused where the file system cannot put a file in place
// without replacing one, nothing written at the name). Else written over at the name, the file as this write leaves
// it, part written too, stamped through the descriptor that wrote it; opened without waiting on a pipe there.
const TCHAR* WriteNew(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes, bool bCreate, FMcpProjectFileStamp& OutWritten)
{
	FString Leaf;
	int Error = 0;
	const int Folder = FolderFor(Root, Relative, true, Leaf, Error);
	const TCHAR* const Staged = bCreate && Folder >= 0 ? CreateStaged(Folder, Leaf, Bytes, OutWritten) : nullptr;
	const int File = Folder >= 0 && !bCreate ? openat(Folder, TCHAR_TO_UTF8(*Leaf), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0664) : -1;
	Error = File < 0 && Folder >= 0 ? errno : Error;
	if (Folder >= 0) close(Folder);
	if (bCreate && Folder >= 0) return Staged;
	if (File < 0) return Error == ELOOP || Error == ENOTDIR ? LinkOnTheWay : NotOpened;
	const bool bWritten = WriteAll(File, Bytes);
	struct stat Stat;
	if (fstat(File, &Stat) == 0) OutWritten = bWritten ? WithContent(StampOf(Stat), Bytes) : StampOf(Stat);
	close(File);
	return bWritten ? nullptr : TEXT("the write failed");
}

FMcpProjectFileStamp StampAt(const FString& Root, const FString& Relative)
{
	FString Leaf;
	int Error = 0;
	const int Folder = FolderFor(Root, Relative, false, Leaf, Error);
	const FMcpProjectFileStamp Out = Folder >= 0 ? StampIn(Folder, Leaf, Error) : FMcpProjectFileStamp();
	if (Folder >= 0) close(Folder);
	return Out;
}

// Stamped before and after the read through one descriptor, so the bytes are those of the file the stamp names: a change
// made while it is read moves its write time past the first stamp, and the read is refused (one that sets it back still
// changes the bytes' SHA-1 the stamp carries, which a later replace or remove compares). Opened without waiting (a
// pipe or a device there is refused through the descriptor, never read).
FString ReadAt(const FString& Root, const FString& Relative, int64 MaxBytes, TArray<uint8>& OutBytes, FMcpProjectFileStamp& OutStamp)
{
	FString Leaf;
	int Error = 0;
	const int Folder = FolderFor(Root, Relative, false, Leaf, Error);
	const int File = Folder >= 0 ? openat(Folder, TCHAR_TO_UTF8(*Leaf), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC) : -1;
	Error = File < 0 && Folder >= 0 ? errno : Error;
	if (Folder >= 0) close(Folder);
	if (File < 0) return Error == ENOENT ? TEXT("") : FolderRefusal(Error);
	struct stat Stat;
	OutStamp = fstat(File, &Stat) == 0 ? StampOf(Stat) : FMcpProjectFileStamp();
	const int64 Want = MaxBytes > 0 ? FMath::Min(MaxBytes, OutStamp.Size) : OutStamp.Size;
	bool bRead = OutStamp.bValid && Want <= MAX_int32;
	if (bRead) OutBytes.SetNumUninitialized(int32(Want));
	for (int64 Done = 0; bRead && Done < Want;)
	{
		const ssize_t Got = read(File, OutBytes.GetData() + Done, Want - Done);
		bRead = Got > 0;
		Done += bRead ? Got : 0;
	}
	Step(TEXT("read"), Leaf);
	const bool bSteady = bRead && fstat(File, &Stat) == 0 && StampOf(Stat) == OutStamp;
	if (bSteady) OutStamp = WithContent(OutStamp, OutBytes);
	close(File);
	return !OutStamp.bValid ? TEXT("it is not a plain file, and it is left as it is") : !bRead ? TEXT("it could not be read whole")
		: bSteady ? TEXT("") : TEXT("it changed while it was read, so it is left as it is");
}

// The new bytes written to a file of their own beside it first; the file there is then moved aside, where no writer
// that opens it by its name reaches it, compared there through a descriptor held on it, and the new file put in its
// place only where none is: nothing another writer put at the name is replaced, a file there that is not Expected goes
// back, and one a program that had it open writes while it is replaced is kept beside it. A file another program puts
// or writes at the name as the new one is put there (PutWhereNone) is reported and left as it is. A file a replace that
// did not finish left aside while no file is at the name is put back first, and nothing is written (PutBackLeftAside).
// All of it with the folder locked (LockFolder), so no other replace or remove there runs between those steps.
FString ReplaceAt(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected, FMcpProjectFileStamp& OutWritten)
{
	FString Leaf, Why;
	int Error = 0;
	bool bLocked = false;
	const int Folder = FolderFor(Root, Relative, !Expected.bValid, Leaf, Error);
	if (Folder < 0) return Expected.bValid && Error == ENOENT ? Gone : FolderRefusal(Error);
	ON_SCOPE_EXIT { close(Folder); }; // the lock goes with it
	if (const TCHAR* Busy = LockFolder(Folder, bLocked)) Why = Busy;
	else if (bLocked) Why = PutBackLeftAside(Folder, Leaf);
	if (Why.IsEmpty() && !Expected.bValid) if (const TCHAR* NotMade = CreateStaged(Folder, Leaf, Bytes, OutWritten)) Why = NotMade;
	if (!Why.IsEmpty() || !Expected.bValid) return Why;
	// Made only where no file is, readable by this user alone until it has the access of the file it replaces.
	const FString Made = BesideName(Leaf, TEXT("mcp-new"));
	const int File = openat(Folder, TCHAR_TO_UTF8(*Made), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	const bool bOwn = File >= 0 && OwnOnly(File), bWritten = bOwn && WriteAll(File, Bytes);
	struct stat Stat;
	const FMcpProjectFileStamp New = File >= 0 && fstat(File, &Stat) == 0 ? StampOf(Stat) : FMcpProjectFileStamp();
	FString Aside;
	int Held = -1;
	bool bPut = false;
	if (!bWritten) Why = File < 0 ? NotOpened : !bOwn ? TEXT("its new file could not be closed to other users, so nothing was changed") : TEXT("the write failed");
	else if (!MoveAside(Folder, Leaf, TEXT("mcp-aside"), Aside, Held, Error)) Why = Error == ENOENT ? Gone : Error == EPERM ? OtherFile : TEXT("it could not be moved aside to be checked");
	else if (const TCHAR* Other = NotExpected(Held, Expected)) Why = MoveBack(Folder, Held, Aside, Leaf, Other);
	else if (const TCHAR* Access = KeepAccess(Held, File, Made)) Why = MoveBack(Folder, Held, Aside, Leaf, Access);
	else
	{
		Step(TEXT("checked"), Aside);
		Why = PutWhereNone(Folder, Made, Leaf, Aside, Held, Expected, New, bPut);
	}
	if (File >= 0) close(File);
	if (bPut) OutWritten = WithContent(New, Bytes);
	else if (File >= 0) unlinkat(Folder, TCHAR_TO_UTF8(*Made), 0); // only the file this call made, part written too
	if (Held >= 0) close(Held);
	return Why;
}

// Moved aside first, where no writer that opens it by its name reaches it, compared there through a descriptor held on
// it, and only then removed; a file that is not the one made goes back (and stays beside it when another was put at
// the name meanwhile), and what a program that had it open writes as it goes is kept beside it. With the folder locked
// (LockFolder), as a replace is.
FString RemoveIfMade(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Made)
{
	FString Leaf, Aside, Why;
	int Error = 0, Held = -1;
	bool bLocked = false;
	const int Folder = FolderFor(Root, Relative, false, Leaf, Error);
	if (Folder < 0) return Error == ENOENT ? TEXT("") : FolderRefusal(Error);
	if (const TCHAR* Busy = LockFolder(Folder, bLocked)) Why = Busy;
	else if (!MoveAside(Folder, Leaf, TEXT("mcp-gone"), Aside, Held, Error)) Why = Error == ENOENT ? TEXT("") : Error == EPERM ? OtherFile : TEXT("it could not be moved aside to be checked");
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
#endif
} // namespace
} // namespace McpProjectFileOpen

bool McpWriteProjectFileStamped(const FString& AbsolutePath, TArrayView<const uint8> Bytes, bool bCreate, FMcpProjectFileStamp& OutWritten, FString& OutError)
{
	OutWritten = FMcpProjectFileStamp();
	const FString Root = McpProjectRootDir();
	const FString Relative = McpProjectFileOpen::UnderProject(AbsolutePath, Root);
	const TCHAR* Why = Relative.IsEmpty() ? McpProjectFileOpen::NotInProject : McpProjectFileOpen::WriteNew(Root, Relative, Bytes, bCreate, OutWritten);
	if (Why) OutError = FString::Printf(TEXT("'%s' was not written: %s."), *AbsolutePath, Why);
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
	const FString Relative = McpProjectFileOpen::UnderProject(AbsolutePath, Root);
	return Relative.IsEmpty() ? FMcpProjectFileStamp() : McpProjectFileOpen::StampAt(Root, Relative);
}

bool McpReadProjectFile(const FString& AbsolutePath, TArray<uint8>& OutBytes, FMcpProjectFileStamp& OutStamp, FString& OutError, int64 MaxBytes)
{
	OutBytes.Reset();
	OutStamp = FMcpProjectFileStamp();
	const FString Root = McpProjectRootDir();
	const FString Relative = McpProjectFileOpen::UnderProject(AbsolutePath, Root);
	const FString Why = Relative.IsEmpty() ? FString(McpProjectFileOpen::NotInProject) : McpProjectFileOpen::ReadAt(Root, Relative, MaxBytes, OutBytes, OutStamp);
	if (!Why.IsEmpty()) OutError = FString::Printf(TEXT("'%s' was not read: %s."), *AbsolutePath, *Why);
	return Why.IsEmpty();
}

bool McpReplaceProjectFile(const FString& AbsolutePath, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected, FMcpProjectFileStamp& OutWritten, FString& OutError)
{
	OutWritten = FMcpProjectFileStamp();
	const FString Root = McpProjectRootDir();
	const FString Relative = McpProjectFileOpen::UnderProject(AbsolutePath, Root);
	const FString Why = Relative.IsEmpty() ? FString(McpProjectFileOpen::NotInProject) : McpProjectFileOpen::ReplaceAt(Root, Relative, Bytes, Expected, OutWritten);
	if (!Why.IsEmpty()) OutError = FString::Printf(TEXT("'%s' was not written: %s."), *AbsolutePath, *Why);
	return Why.IsEmpty();
}

bool McpRemoveProjectFile(const FString& AbsolutePath, const FMcpProjectFileStamp& Made, FString& OutError)
{
	const FString Root = McpProjectRootDir();
	const FString Relative = McpProjectFileOpen::UnderProject(AbsolutePath, Root);
	const FString Why = Relative.IsEmpty() ? FString(McpProjectFileOpen::NotInProject) : McpProjectFileOpen::RemoveIfMade(Root, Relative, Made);
	if (!Why.IsEmpty()) OutError = FString::Printf(TEXT("'%s' was not removed: %s."), *AbsolutePath, *Why);
	return Why.IsEmpty();
}

bool McpWriteProjectText(const FString& AbsolutePath, const FString& Text, FString& OutError)
{
	const FTCHARToUTF8 Utf8(*Text, Text.Len());
	return McpWriteProjectFile(AbsolutePath, TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()), OutError);
}
