#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFilePlatform.h"

#if !PLATFORM_WINDOWS
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpFileProtocol.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

DEFINE_LOG_CATEGORY_STATIC(LogMcpProjectFileWrite, Log, All);

namespace McpProjectFilePlatform
{
namespace
{
using McpFileProtocol::EOutcome;
using McpFileProtocol::FCaller;
using McpFileProtocol::FReport;

// Where a write under way names its folder, so the editor's next start puts right what it did not finish.
const TCHAR* const UnderWayFolder = TEXT("Saved/EngineWire/FileOps");

void EnsureHash()
{
	static const bool bSet = [] { McpFileProtocol::Hash = &HashBytes; return true; }();
	(void)bSet;
}

// Each folder of Relative opened inside the one before it, never through a link (bMake: a missing one made, 0775), so a
// link put there after the resolver's check fails the open instead of carrying the write elsewhere. A "." or ".." in it
// (the resolver leaves none, but a registry file read at startup is only a file) is refused. OutLeaf: its last part.
int OpenFolderOf(const FString& Root, const FString& Relative, bool bMake, FString& OutLeaf, int& OutError)
{
	TArray<FString> Names;
	Relative.ParseIntoArray(Names, TEXT("/"), true);
	OutError = EINVAL;
	if (Names.Num() == 0 || Names.Contains(TEXT(".")) || Names.Contains(TEXT(".."))) return -1;
	int Folder = open(TCHAR_TO_UTF8(*Root), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	OutError = Folder < 0 ? errno : 0;
	for (int32 Index = 0; Folder >= 0 && Index + 1 < Names.Num(); ++Index)
	{
		if (bMake) mkdirat(Folder, TCHAR_TO_UTF8(*Names[Index]), 0775); // there already is fine; a link there fails the open
		const int Inner = openat(Folder, TCHAR_TO_UTF8(*Names[Index]), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		OutError = Inner < 0 ? errno : 0;
		close(Folder);
		Folder = Inner;
	}
	OutLeaf = Names.Last();
	return Folder;
}

FString FolderRefusal(int Error, const TCHAR* Else = NotOpened)
{
	return Error == ELOOP || Error == ENOTDIR ? FString(LinkOnTheWay) : Error == ENOENT ? FString(TEXT("its folder is not there")) : FString(Else);
}

FString NamesOf(const char (*Names)[FReport::NameBytes], int Count)
{
	FString Out;
	const int Named = FMath::Min(Count, FReport::MaxNames);
	for (int Index = 0; Index < Named; ++Index) Out += (Index ? TEXT(", ") : TEXT("")) + FString(UTF8_TO_TCHAR(Names[Index]));
	if (Count > Named) Out += FString::Printf(TEXT(" and %d more"), Count - Named);
	return Out;
}

// Why, and every file kept beside the name or left as it is.
FString Describe(const FReport& Report)
{
	FString Out = UTF8_TO_TCHAR(Report.Why);
	if (Report.Error != 0) Out += FString::Printf(TEXT(" (%s)"), UTF8_TO_TCHAR(strerror(Report.Error)));
	if (Report.NumKept > 0) Out += TEXT("; kept beside it: ") + NamesOf(Report.Kept, Report.NumKept);
	if (Report.NumLeft > 0) Out += TEXT("; left as they are: ") + NamesOf(Report.Left, Report.NumLeft);
	return Out;
}

// One write's caller. Its folder is named in the registry when the write is about to make its op folder there (a write
// refused before, or done in place, needs no entry). The entry is locked while the write runs, so an editor that starts
// meanwhile leaves it: one is acted on, and removed, only by who holds its lock.
struct FUnderWay
{
	const FString Root, Folder;
	const FMcpProjectFileStaged* const Staged;
	int Registry = -1, Entry = -1;
	FString Name;
	FUnderWay(const FString& InRoot, const FString& InFolder, const FMcpProjectFileStaged* InStaged) : Root(InRoot), Folder(InFolder), Staged(InStaged) {}
	McpFileProtocol::FCaller Caller()
	{
		McpFileProtocol::FCaller Out;
		Out.Context = this;
		Out.UnderWay = [](void* Context) { return static_cast<FUnderWay*>(Context)->Take(); };
		if (Staged && *Staged) Out.Staged = [](void* Context, const FMcpProjectFileStamp& New) { return (*static_cast<FUnderWay*>(Context)->Staged)(New); };
		return Out;
	}
	const char* Take()
	{
		FString Leaf;
		int Error = 0;
		Registry = OpenFolderOf(Root, FString(UnderWayFolder) / TEXT("x"), true, Leaf, Error);
		const FTCHARToUTF8 Text(*(TEXT("/") + Folder)); // under the project; never empty, which is an entry not written yet
		// Again under another name where a starting editor took the entry's lock before this could.
		for (int Try = 0; Registry >= 0 && Entry < 0 && Try < 8; ++Try)
		{
			Name = FGuid::NewGuid().ToString(EGuidFormats::Digits);
			Entry = openat(Registry, TCHAR_TO_UTF8(*Name), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
			struct stat Held, Named;
			const bool bOurs = Entry >= 0 && (flock(Entry, LOCK_EX | LOCK_NB) == 0 || errno != EWOULDBLOCK) &&
				write(Entry, Text.Get(), size_t(Text.Length())) == ssize_t(Text.Length()) && fstat(Entry, &Held) == 0 &&
				fstatat(Registry, TCHAR_TO_UTF8(*Name), &Named, AT_SYMLINK_NOFOLLOW) == 0 && Held.st_ino == Named.st_ino;
			Error = errno;
			if (bOurs || Entry < 0) break;
			End(true, false);
		}
		errno = Error;
		return Entry >= 0 ? nullptr : "it could not be named in Saved/EngineWire/FileOps, which puts a write the editor does not finish right";
	}
	// bDone: nothing of the write is left to put right.
	void End(bool bDone, bool bLast = true)
	{
		if (Entry >= 0 && bDone) unlinkat(Registry, TCHAR_TO_UTF8(*Name), 0);
		if (Entry >= 0) close(Entry);
		if (Registry >= 0 && bLast) close(Registry);
		Entry = -1, Registry = bLast ? -1 : Registry;
	}
};

template <typename FDo>
FString AtFolder(const FString& Root, const FString& Relative, bool bMake, bool bGoneIsDone, FDo&& Do, const FMcpProjectFileStaged* Staged = nullptr)
{
	FString Leaf;
	int Error = 0;
	const int Folder = OpenFolderOf(Root, Relative, bMake, Leaf, Error);
	if (Folder < 0) return bGoneIsDone && Error == ENOENT ? FString() : FolderRefusal(Error);
	FUnderWay UnderWay(Root, FPaths::GetPath(Relative), Staged);
	EnsureHash();
	const FReport Report = Do(Folder, TCHAR_TO_UTF8(*Leaf), UnderWay.Caller());
	close(Folder);
	UnderWay.End(Report.NumLeft == 0 && !Report.bUnlisted && Report.Outcome != EOutcome::Busy);
	const bool bDone = Report.Outcome == EOutcome::Written || (bGoneIsDone && Report.Outcome == EOutcome::Gone);
	if (bDone && (Report.NumKept > 0 || Report.NumLeft > 0 || Report.Recovered > 0))
		UE_LOG(LogMcpProjectFileWrite, Warning, TEXT("'%s': %s"), *Relative, *Describe(Report));
	return bDone ? FString() : Describe(Report);
}
} // namespace

FString Write(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes)
{
	return AtFolder(Root, Relative, true, false, [&](int Folder, const char* Leaf, const FCaller& Caller) {
		return McpFileProtocol::Write(Folder, Leaf, Bytes.GetData(), size_t(Bytes.Num()), McpFileProtocol::EWant::Any, FMcpProjectFileStamp(), 0664, Caller);
	});
}

FString Replace(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected,
	FMcpProjectFileStamp& OutWritten, bool& bOutChanged, const FMcpProjectFileStaged& Staged)
{
	const McpFileProtocol::EWant Want = Expected.bValid ? McpFileProtocol::EWant::Expected : McpFileProtocol::EWant::Absent;
	const auto Do = [&](int Folder, const char* Leaf, const FCaller& Caller) {
		const FReport Report = McpFileProtocol::Write(Folder, Leaf, Bytes.GetData(), size_t(Bytes.Num()), Want, Expected, 0664, Caller);
		OutWritten = Report.Outcome == EOutcome::Written ? Report.Written : FMcpProjectFileStamp();
		bOutChanged = Report.bChanged;
		return Report;
	};
	return AtFolder(Root, Relative, !Expected.bValid, false, Do, &Staged);
}

FString Remove(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Made)
{
	return AtFolder(Root, Relative, false, true,
		[&](int Folder, const char* Leaf, const FCaller& Caller) { return McpFileProtocol::Remove(Folder, Leaf, Made, Caller); });
}

FString MayChange(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Expected)
{
	FString Leaf;
	int Error = 0;
	const int Folder = OpenFolderOf(Root, Relative, false, Leaf, Error);
	if (Folder < 0) return FolderRefusal(Error);
	FReport Report;
	const bool bMay = McpFileProtocol::MayChange(Folder, TCHAR_TO_UTF8(*Leaf), Expected, Report);
	close(Folder);
	return bMay ? FString() : Describe(Report);
}

FString MakeOwnFolder(const FString& Root, const FString& Relative)
{
	FString Leaf;
	int Error = 0;
	const int Folder = OpenFolderOf(Root, Relative, true, Leaf, Error);
	if (Folder < 0) return FolderRefusal(Error);
	const int Made = McpFileProtocol::MakeOwnFolder(Folder, TCHAR_TO_UTF8(*Leaf));
	const FString Why = Made >= 0 ? FString() : FString::Printf(TEXT("a folder only this user may enter could not be made (%s)"), UTF8_TO_TCHAR(strerror(errno)));
	if (Made >= 0) close(Made);
	close(Folder);
	return Why;
}

FString IsOwnFolder(const FString& Root, const FString& Relative)
{
	FString Leaf;
	int Error = 0;
	const int Folder = OpenFolderOf(Root, Relative / TEXT("x"), false, Leaf, Error);
	if (Folder < 0) return FolderRefusal(Error);
	const bool bOwn = McpFileProtocol::IsOwnFolder(Folder);
	close(Folder);
	return bOwn ? FString() : FString(NotOwnFolder);
}

FString Read(const FString& Root, const FString& Relative, TArray<uint8>& OutBytes, FMcpProjectFileStamp& OutStamp)
{
	FString Leaf;
	int Error = 0;
	const int Folder = OpenFolderOf(Root, Relative, false, Leaf, Error);
	const int File = Folder >= 0 ? openat(Folder, TCHAR_TO_UTF8(*Leaf), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC) : -1;
	Error = File < 0 && Folder >= 0 ? errno : Error;
	if (Folder >= 0) close(Folder);
	if (File < 0) return Error == ENOENT ? FString() : FolderRefusal(Error, NotRead);
	EnsureHash();
	bool bPlain = false;
	// Its size first: one too large for the bytes to be given is not read at all.
	OutStamp = McpFileProtocol::IdentityOfFile(File, false, &bPlain);
	const bool bFits = !OutStamp.bValid || OutStamp.Size <= MAX_int32;
	if (bFits) OutStamp = McpFileProtocol::IdentityOfFile(File, true, &bPlain);
	bool bRead = bFits && OutStamp.bValid && OutStamp.Size <= MAX_int32;
	if (bRead) OutBytes.SetNumUninitialized(int32(OutStamp.Size));
	for (int64 Done = 0; bRead && Done < OutStamp.Size;)
	{
		const ssize_t Got = pread(File, OutBytes.GetData() + Done, size_t(OutStamp.Size - Done), off_t(Done));
		bRead = Got > 0 || (Got < 0 && errno == EINTR);
		Done += Got > 0 ? Got : 0;
	}
	close(File);
	uint8_t Sha1[20];
	if (bRead) HashBytes(OutBytes.GetData(), size_t(OutBytes.Num()), Sha1);
	const bool bSame = bRead && FMemory::Memcmp(Sha1, OutStamp.Sha1, sizeof(Sha1)) == 0; // the bytes read are the stamp's
	if (!bSame) OutStamp = FMcpProjectFileStamp(), OutBytes.Reset();
	return bSame ? FString() : !bPlain ? FString(TEXT("it is not a plain file")) : !bFits ? FString(TEXT("it is too large to be read whole")) : FString(TEXT("it changed as it was read"));
}

int32 Recover(const FString& Root)
{
	FString Leaf;
	int Error = 0;
	const int Registry = OpenFolderOf(Root, FString(UnderWayFolder) / TEXT("x"), false, Leaf, Error);
	if (Registry < 0) return 0;
	EnsureHash();
	TArray<FString> Names;
	DIR* const Listing = fdopendir(dup(Registry));
	for (struct dirent* Item = Listing ? readdir(Listing) : nullptr; Item; Item = readdir(Listing))
		if (Item->d_name[0] != '.') Names.Add(UTF8_TO_TCHAR(Item->d_name));
	if (Listing) closedir(Listing);
	int32 Put = 0;
	for (const FString& Name : Names)
	{
		char Text[4096] = {}; // a path of up to PATH_MAX
		const int Entry = openat(Registry, TCHAR_TO_UTF8(*Name), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
		const bool bRunning = Entry >= 0 && flock(Entry, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK; // its write, in another editor
		const ssize_t Got = Entry >= 0 && !bRunning ? read(Entry, Text, sizeof(Text) - 1) : -1;
		const int Folder = Got > 0 ? OpenFolderOf(Root, FString(UTF8_TO_TCHAR(Text)) / TEXT("x"), false, Leaf, Error) : -1;
		const FReport Report = Folder >= 0 ? McpFileProtocol::Recover(Folder) : FReport();
		if (Folder >= 0) close(Folder);
		if (Folder >= 0 && (Report.NumLeft > 0 || Report.Outcome != EOutcome::Written))
			UE_LOG(LogMcpProjectFileWrite, Warning, TEXT("'%s': %s"), UTF8_TO_TCHAR(Text), *Describe(Report));
		const bool bNamesNone = Got == 0 || (Got > 0 && Folder < 0 && Error == EINVAL);
		if (Got > 0 && Folder < 0 && !bNamesNone)
			UE_LOG(LogMcpProjectFileWrite, Display, TEXT("'%s' cannot be opened now (%s): a write the editor did not finish there is put right at a later start"), UTF8_TO_TCHAR(Text), UTF8_TO_TCHAR(strerror(Error)));
		// The entry goes once its folder is put right, or when it names none (empty: not written yet, so its write never
		// began; a path out of the project). A folder that is not found or cannot be opened now may be back at a later start
		// (on a drive that is not mounted, renamed for a while), with the file that was moved aside in it: its entry stays.
		if (bNamesNone || (Folder >= 0 && Report.NumLeft == 0 && Report.Outcome == EOutcome::Written)) unlinkat(Registry, TCHAR_TO_UTF8(*Name), 0);
		if (Entry >= 0) close(Entry);
		Put += Report.Recovered > 0 ? 1 : 0;
	}
	close(Registry);
	return Put;
}
} // namespace McpProjectFilePlatform
#endif
