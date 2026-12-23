#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFilePlatform.h"

#if PLATFORM_WINDOWS
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Windows/WindowsHWrapper.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#include <sddl.h>
#include "Windows/HideWindowsPlatformTypes.h"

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

// The file open as Handle (with DELETE) goes when the handle closes; false where the file system will not have it.
bool GoesWithHandle(HANDLE Handle)
{
	FILE_DISPOSITION_INFO Remove = {1};
	return SetFileInformationByHandle(Handle, FileDispositionInfo, &Remove, static_cast<DWORD>(sizeof(Remove))) != 0;
}

const TCHAR* const MadeStays = TEXT(", and the file it had made there could not be removed");
const TCHAR* const NotThere = TEXT("the expected file is not there");
const TCHAR* const NotExpected = TEXT("the file there is not the one expected");

// Root/Relative opened as asked; a file reached through a link (or a junction) is closed again (one this open made goes
// with it) and nullptr given, OutWhy saying so. bMade: this open made the file, and with nullptr given, it is still there.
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
	bMade = bMade && !GoesWithHandle(Handle);
	CloseHandle(Handle);
	OutWhy = FString(LinkOnTheWay) + (bMade ? MadeStays : TEXT(""));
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

// Bytes over the open file from its start, flushed. Time: the write time it then gets (Windows would otherwise set it
// again when the handle closes, after a stamp was taken); null leaves that to Windows. OutWritten: its stamp as written.
bool WriteThrough(HANDLE Handle, TArrayView<const uint8> Bytes, const FILETIME* Time, FMcpProjectFileStamp* OutWritten)
{
	LARGE_INTEGER Start = {};
	DWORD Written = 0;
	const DWORD Size = static_cast<DWORD>(Bytes.Num());
	const bool bWritten = SetFilePointerEx(Handle, Start, nullptr, FILE_BEGIN) && SetEndOfFile(Handle) &&
		WriteFile(Handle, Bytes.GetData(), Size, &Written, nullptr) && Written == Size && FlushFileBuffers(Handle) &&
		(!Time || SetFileTime(Handle, nullptr, nullptr, Time));
	if (bWritten && OutWritten)
	{
		const TArray<uint8> Copy(Bytes.GetData(), Bytes.Num());
		*OutWritten = StampOf(Handle, &Copy);
	}
	return bWritten;
}

// The user this editor runs as: a TOKEN_USER with its SID behind it, empty when unknown.
TArray<uint8> ThisUser()
{
	TArray<uint8> Out;
	HANDLE Token = nullptr;
	DWORD Size = 0;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token)) return Out;
	GetTokenInformation(Token, TokenUser, nullptr, 0, &Size);
	Out.SetNumZeroed(int32(Size));
	if (!GetTokenInformation(Token, TokenUser, Out.GetData(), Size, &Size)) Out.Reset();
	CloseHandle(Token);
	return Out;
}

PSID SidOf(const TArray<uint8>& User)
{
	return User.Num() > 0 ? reinterpret_cast<const TOKEN_USER*>(User.GetData())->User.Sid : nullptr;
}

// What an access entry must allow for its user to put, change or take a file in a folder, or to give itself that.
constexpr DWORD Writes = GENERIC_ALL | GENERIC_WRITE | FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY | FILE_DELETE_CHILD | DELETE | WRITE_DAC | WRITE_OWNER;

// The folder open as Handle is User's, and no one but User, the system and the administrators may write in it.
bool OwnedAlone(HANDLE Handle, PSID User)
{
	constexpr SECURITY_INFORMATION Asked = OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;
	DWORD Size = 0;
	GetKernelObjectSecurity(Handle, Asked, nullptr, 0, &Size);
	TArray<uint8> Security;
	Security.SetNumZeroed(int32(Size));
	PSID Owner = nullptr;
	PACL List = nullptr;
	::BOOL bThere = 0, bDefault = 0;
	bool bOwn = User && Size > 0 && GetKernelObjectSecurity(Handle, Asked, Security.GetData(), Size, &Size) &&
		GetSecurityDescriptorOwner(Security.GetData(), &Owner, &bDefault) && Owner && EqualSid(Owner, User) &&
		GetSecurityDescriptorDacl(Security.GetData(), &bThere, &List, &bDefault) && bThere && List; // no list: everyone may
	for (DWORD Index = 0; bOwn && Index < List->AceCount; ++Index)
	{
		void* Entry = nullptr;
		bOwn = GetAce(List, Index, &Entry) != 0;
		ACCESS_ALLOWED_ACE* const Ace = static_cast<ACCESS_ALLOWED_ACE*>(Entry);
		if (!bOwn || Ace->Header.AceType == ACCESS_DENIED_ACE_TYPE) continue;
		const PSID Who = &Ace->SidStart;
		bOwn = Ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE && ((Ace->Mask & Writes) == 0 || EqualSid(Who, User) ||
			IsWellKnownSid(Who, WinLocalSystemSid) || IsWellKnownSid(Who, WinBuiltinAdministratorsSid));
	}
	return bOwn;
}
} // namespace

FString Write(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes)
{
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Root + Relative), true);
	FString Why;
	bool bMade = false;
	const HANDLE Handle = OpenInside(Root, Relative, GENERIC_WRITE, FILE_SHARE_READ, OPEN_ALWAYS, Why, bMade);
	if (!Handle) return Why.IsEmpty() ? FString(NotOpened) : Why;
	const bool bWritten = WriteThrough(Handle, Bytes, nullptr, nullptr);
	const bool bStays = bMade && !bWritten && !GoesWithHandle(Handle);
	CloseHandle(Handle);
	return bWritten ? FString() : FString(TEXT("the write failed")) + (bStays ? MadeStays : TEXT(""));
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
	bOutChanged = !Handle && bMade;
	if (!Handle) return Why.IsEmpty() ? FString(NotThere) : Why;
	TArray<uint8> Was;
	FILETIME WasTime, Now;
	const bool bExpected = !Expected.bValid || (ReadWhole(Handle, Was) && StampOf(Handle, &Was).Same(Expected) && GetFileTime(Handle, nullptr, nullptr, &WasTime));
	GetSystemTimeAsFileTime(&Now);
	const bool bWritten = bExpected && WriteThrough(Handle, Bytes, &Now, &OutWritten);
	// Not all written: a first file goes with the handle, one written over gets its bytes and its write time back through it.
	bOutChanged = bExpected && !bWritten && !(bMade ? GoesWithHandle(Handle) : WriteThrough(Handle, Was, &WasTime, nullptr));
	CloseHandle(Handle);
	return !bExpected ? FString(NotExpected) : bWritten ? FString()
		: FString(TEXT("the write failed")) + (!bOutChanged ? TEXT("") : bMade ? MadeStays : TEXT(", and the file there could not be put back as it was"));
}

FString MayChange(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Expected)
{
	FString Why;
	bool bMade = false;
	const HANDLE Handle = OpenInside(Root, Relative, GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ, OPEN_EXISTING, Why, bMade);
	if (!Handle) return Why.IsEmpty() ? FString(NotThere) : Why;
	TArray<uint8> Was;
	const bool bExpected = ReadWhole(Handle, Was) && StampOf(Handle, &Was).Same(Expected);
	CloseHandle(Handle);
	return bExpected ? FString() : FString(NotExpected);
}

FString MakeOwnFolder(const FString& Root, const FString& Relative)
{
	// Made with its access: all of it to this user, the system and the administrators, for what is made in it too, and
	// nothing from the folder it is in.
	const FString Folder = Root + Relative;
	const TArray<uint8> User = ThisUser();
	SECURITY_ATTRIBUTES Access = {static_cast<DWORD>(sizeof(Access)), nullptr, 0};
	LPWSTR Sid = nullptr;
	const bool bAccess = User.Num() > 0 && ConvertSidToStringSidW(SidOf(User), &Sid) && ConvertStringSecurityDescriptorToSecurityDescriptorW(
		*FString::Printf(TEXT("O:%sD:P(A;OICI;FA;;;%s)(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)"), Sid, Sid), SDDL_REVISION_1, &Access.lpSecurityDescriptor, nullptr);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Folder), true);
	const bool bMade = bAccess && CreateDirectoryW(*Folder, &Access);
	if (Access.lpSecurityDescriptor) LocalFree(Access.lpSecurityDescriptor);
	if (Sid) LocalFree(Sid);
	if (!bMade) return TEXT("a folder only this user may enter could not be made");
	if (OpenedFolder(Folder).Equals(OpenedFolder(Root) / Relative, ESearchCase::IgnoreCase)) return FString();
	RemoveDirectoryW(*Folder); // made by this call, still empty
	return LinkOnTheWay;
}

FString IsOwnFolder(const FString& Root, const FString& Relative)
{
	const HANDLE Handle = CreateFileW(*(Root + Relative), READ_CONTROL | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	if (Handle == INVALID_HANDLE_VALUE) return NotRead;
	const bool bAsAsked = OpenedPath(Handle).Equals(OpenedFolder(Root) / Relative, ESearchCase::IgnoreCase);
	const TArray<uint8> User = ThisUser();
	const bool bOwn = OwnedAlone(Handle, SidOf(User));
	CloseHandle(Handle);
	return !bAsAsked ? FString(LinkOnTheWay) : bOwn ? FString() : FString(NotOwnFolder);
}

FString Remove(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Made)
{
	FString Why;
	bool bMade = false;
	const HANDLE Handle = OpenInside(Root, Relative, GENERIC_READ | DELETE, FILE_SHARE_READ, OPEN_EXISTING, Why, bMade);
	if (!Handle) return Why;
	TArray<uint8> Was;
	const bool bOurs = ReadWhole(Handle, Was) && StampOf(Handle, &Was).Same(Made);
	const bool bRemoved = bOurs && GoesWithHandle(Handle);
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
