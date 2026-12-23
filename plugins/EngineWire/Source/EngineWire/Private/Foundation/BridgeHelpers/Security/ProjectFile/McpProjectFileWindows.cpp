#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFilePlatform.h"

#if PLATFORM_WINDOWS
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Windows/WindowsHWrapper.h"

// Windows: each file is opened through one handle that lets no other program write it while it is read, compared and
// written (share mode), and what was opened must be the path asked for (the project folder as opened, plus the part
// under it, which must have no link). A write is made in place through that handle: a stop in the middle can leave part
// of one (the op-folder protocol of POSIX is not built here yet).
namespace McpProjectFilePlatform
{
namespace
{
// The path Windows opened, every link and junction on the way followed, with forward slashes; empty when unknown.
FString OpenedPath(HANDLE Handle)
{
	TCHAR Buffer[1024];
	const DWORD Length = GetFinalPathNameByHandleW(Handle, Buffer, static_cast<DWORD>(UE_ARRAY_COUNT(Buffer)), FILE_NAME_NORMALIZED);
	FString Path = Length > 0 && Length < UE_ARRAY_COUNT(Buffer) ? FString(Buffer) : FString();
	Path.ReplaceInline(TEXT("\\"), TEXT("/"));
	return Path;
}

FString OpenedFolder(const FString& Folder)
{
	const HANDLE Handle = CreateFileW(*Folder, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
		OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	if (Handle == INVALID_HANDLE_VALUE) return FString();
	const FString Path = OpenedPath(Handle);
	CloseHandle(Handle);
	return Path;
}

// Root/Relative opened as asked; a file reached through a link (or a junction) is closed again (one this open made goes
// with it) and nullptr given, OutWhy saying so. bMade: this open made the file.
HANDLE OpenInside(const FString& Root, const FString& Relative, DWORD Access, DWORD Share, DWORD Disposition, FString& OutWhy, bool& bMade)
{
	const FString RootOpened = OpenedFolder(Root);
	const DWORD Drop = Disposition == OPEN_EXISTING ? DWORD(0) : DWORD(DELETE); // asked for where this open may make the file (removed below)
	const HANDLE Handle = CreateFileW(*(Root + Relative), Access | Drop, Share, nullptr, Disposition, FILE_ATTRIBUTE_NORMAL, nullptr);
	const DWORD Error = GetLastError();
	if (Handle == INVALID_HANDLE_VALUE)
	{
		OutWhy = Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND ? TEXT("") : Error == ERROR_FILE_EXISTS ? TEXT("a file is at the name")
			: Error == ERROR_SHARING_VIOLATION ? TEXT("another program has it open for writing")
			: (Access & (GENERIC_WRITE | DELETE)) != 0 ? NotOpened : NotRead;
		return nullptr;
	}
	bMade = Disposition == CREATE_NEW || (Disposition == OPEN_ALWAYS && Error != ERROR_ALREADY_EXISTS);
	if (!RootOpened.IsEmpty() && OpenedPath(Handle).Equals(RootOpened / Relative, ESearchCase::IgnoreCase)) return Handle;
	FILE_DISPOSITION_INFO Remove = {1}; // the file this open made out there goes with the handle
	if (bMade) SetFileInformationByHandle(Handle, FileDispositionInfo, &Remove, static_cast<DWORD>(sizeof(Remove)));
	CloseHandle(Handle);
	OutWhy = LinkOnTheWay;
	return nullptr;
}

FMcpProjectFileStamp StampOf(HANDLE Handle, const TArray<uint8>* Bytes)
{
	BY_HANDLE_FILE_INFORMATION Info;
	FMcpProjectFileStamp Out;
	if (!GetFileInformationByHandle(Handle, &Info)) return Out;
	const uint64 Ticks = (uint64(Info.ftLastWriteTime.dwHighDateTime) << 32) | Info.ftLastWriteTime.dwLowDateTime;
	Out.bValid = true;
	Out.Dev = Info.dwVolumeSerialNumber;
	Out.Ino = (uint64(Info.nFileIndexHigh) << 32) | Info.nFileIndexLow;
	Out.Size = int64((uint64(Info.nFileSizeHigh) << 32) | Info.nFileSizeLow);
	Out.MtimeSec = int64(Ticks / 10000000ull), Out.MtimeNsec = int64(Ticks % 10000000ull) * 100;
	if (Bytes) HashBytes(Bytes->GetData(), size_t(Bytes->Num()), Out.Sha1), Out.bHashed = true;
	return Out;
}

bool ReadWhole(HANDLE Handle, TArray<uint8>& OutBytes)
{
	LARGE_INTEGER Size = {}, Start = {};
	if (!GetFileSizeEx(Handle, &Size) || Size.QuadPart > MAX_int32 || !SetFilePointerEx(Handle, Start, nullptr, FILE_BEGIN)) return false;
	OutBytes.SetNumUninitialized(int32(Size.QuadPart));
	DWORD Read = 0;
	return Size.QuadPart == 0 || (ReadFile(Handle, OutBytes.GetData(), DWORD(Size.QuadPart), &Read, nullptr) && int64(Read) == Size.QuadPart);
}

// Bytes over the open file from its start, flushed, and the file as written stamped: its write time is set here, as
// Windows would otherwise set it again when the handle closes, after the stamp was taken.
bool WriteThrough(HANDLE Handle, TArrayView<const uint8> Bytes, FMcpProjectFileStamp* OutWritten)
{
	LARGE_INTEGER Start = {};
	DWORD Written = 0;
	const DWORD Size = static_cast<DWORD>(Bytes.Num());
	FILETIME Now;
	GetSystemTimeAsFileTime(&Now);
	const bool bWritten = SetFilePointerEx(Handle, Start, nullptr, FILE_BEGIN) && SetEndOfFile(Handle) &&
		WriteFile(Handle, Bytes.GetData(), Size, &Written, nullptr) && Written == Size && FlushFileBuffers(Handle) &&
		(!OutWritten || SetFileTime(Handle, nullptr, nullptr, &Now));
	if (bWritten && OutWritten)
	{
		const TArray<uint8> Copy(Bytes.GetData(), Bytes.Num());
		*OutWritten = StampOf(Handle, &Copy);
	}
	return bWritten;
}
} // namespace

FString Write(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes)
{
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Root + Relative), true);
	FString Why;
	bool bMade = false;
	const HANDLE Handle = OpenInside(Root, Relative, GENERIC_WRITE, FILE_SHARE_READ, OPEN_ALWAYS, Why, bMade);
	if (!Handle) return Why.IsEmpty() ? FString(NotOpened) : Why;
	const bool bWritten = WriteThrough(Handle, Bytes, nullptr);
	CloseHandle(Handle);
	return bWritten ? FString() : FString(TEXT("the write failed"));
}

FString Read(const FString& Root, const FString& Relative, TArray<uint8>& OutBytes, FMcpProjectFileStamp& OutStamp)
{
	FString Why;
	bool bMade = false;
	const HANDLE Handle = OpenInside(Root, Relative, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, Why, bMade);
	if (!Handle) return Why;
	const bool bRead = ReadWhole(Handle, OutBytes);
	OutStamp = bRead ? StampOf(Handle, &OutBytes) : FMcpProjectFileStamp();
	CloseHandle(Handle);
	return bRead ? FString() : FString(TEXT("it could not be read whole"));
}

FString Replace(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected,
	FMcpProjectFileStamp& OutWritten, bool& bOutChanged, const FMcpProjectFileStaged& Staged)
{
	(void)Staged; // written over in place: the file's stamp is known only once it is written
	if (!Expected.bValid) IFileManager::Get().MakeDirectory(*FPaths::GetPath(Root + Relative), true);
	FString Why;
	bool bMade = false;
	// Over the expected file only (others may read it, not write it), else only where none is.
	const DWORD Disposition = Expected.bValid ? DWORD(OPEN_EXISTING) : DWORD(CREATE_NEW);
	const HANDLE Handle = OpenInside(Root, Relative, GENERIC_READ | GENERIC_WRITE, Expected.bValid ? FILE_SHARE_READ : 0, Disposition, Why, bMade);
	if (!Handle) return Why.IsEmpty() ? FString(TEXT("the expected file is not there")) : Why;
	TArray<uint8> Was;
	const bool bExpected = !Expected.bValid || (ReadWhole(Handle, Was) && StampOf(Handle, &Was).Same(Expected));
	const bool bWritten = bExpected && WriteThrough(Handle, Bytes, &OutWritten);
	// Not all written: a first file goes with the handle, one written over gets its bytes back through it.
	FILE_DISPOSITION_INFO Remove = {1};
	if (bMade && !bWritten) SetFileInformationByHandle(Handle, FileDispositionInfo, &Remove, static_cast<DWORD>(sizeof(Remove)));
	bOutChanged = bExpected && Expected.bValid && !bWritten && !WriteThrough(Handle, Was, nullptr);
	CloseHandle(Handle);
	return !bExpected ? FString(TEXT("the file there is not the one expected")) : bWritten ? FString()
		: bOutChanged ? FString(TEXT("the write failed, and the file there could not be put back as it was")) : FString(TEXT("the write failed"));
}

FString MakeOwnFolder(const FString& Root, const FString& Relative)
{
	const FString Folder = Root + Relative;
	return !IFileManager::Get().DirectoryExists(*Folder) && IFileManager::Get().MakeDirectory(*Folder, true) ? FString() : FString(TEXT("the folder could not be made"));
}

FString Remove(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Made)
{
	FString Why;
	bool bMade = false;
	const HANDLE Handle = OpenInside(Root, Relative, GENERIC_READ | DELETE, FILE_SHARE_READ, OPEN_EXISTING, Why, bMade);
	if (!Handle) return Why;
	TArray<uint8> Was;
	const bool bOurs = ReadWhole(Handle, Was) && StampOf(Handle, &Was).Same(Made);
	FILE_DISPOSITION_INFO Gone = {1};
	const bool bRemoved = bOurs && SetFileInformationByHandle(Handle, FileDispositionInfo, &Gone, static_cast<DWORD>(sizeof(Gone)));
	CloseHandle(Handle);
	// The name goes when the last handle on the file closes: one another program holds keeps it there until then.
	const bool bPending = bRemoved && GetFileAttributesW(*(Root + Relative)) != INVALID_FILE_ATTRIBUTES;
	return !bOurs ? FString(TEXT("the file there is not the one this call made")) : !bRemoved ? FString(TEXT("it could not be removed"))
		: bPending ? FString(TEXT("its removal waits until another program closes it")) : FString();
}

int32 Recover(const FString& Root)
{
	(void)Root; // a write here is made through one handle and leaves no folder of its own behind
	return 0;
}
} // namespace McpProjectFilePlatform
#endif
