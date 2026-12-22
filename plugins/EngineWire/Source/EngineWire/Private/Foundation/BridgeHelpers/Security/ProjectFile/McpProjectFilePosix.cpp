#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFilePlatform.h"

#if !PLATFORM_WINDOWS
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpFileProtocol.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

DEFINE_LOG_CATEGORY_STATIC(LogMcpProjectFileWrite, Log, All);

namespace McpProjectFilePlatform
{
namespace
{
using McpFileProtocol::EOutcome;
using McpFileProtocol::FReport;

// Where a write under way names its folder, so the editor's next start puts right what it did not finish.
const TCHAR* const UnderWayFolder = TEXT("Saved/EngineWire/FileOps");

void EnsureHash()
{
	static const bool bSet = [] { McpFileProtocol::Hash = &HashBytes; return true; }();
	(void)bSet;
}

// Each folder of Relative opened inside the one before it, never through a link (bMake: a missing one made, 0775), so a
// link put there after the resolver's check fails the open instead of carrying the write elsewhere. OutLeaf: the last
// part of Relative.
int OpenFolderOf(const FString& Root, const FString& Relative, bool bMake, FString& OutLeaf, int& OutError)
{
	TArray<FString> Names;
	Relative.ParseIntoArray(Names, TEXT("/"), true);
	OutError = EINVAL;
	if (Names.Num() == 0) return -1;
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

FString FolderRefusal(int Error)
{
	return Error == ELOOP || Error == ENOTDIR ? FString(LinkOnTheWay) : Error == ENOENT ? FString(TEXT("its folder is not there")) : FString(NotOpened);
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

struct FUnderWay
{
	int Registry = -1;
	FString Name;
	explicit FUnderWay(const FString& Root, const FString& Folder)
	{
		FString Leaf;
		int Error = 0;
		Registry = OpenFolderOf(Root, FString(UnderWayFolder) / TEXT("x"), true, Leaf, Error);
		Name = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FTCHARToUTF8 Text(*Folder);
		const int File = Registry >= 0 ? openat(Registry, TCHAR_TO_UTF8(*Name), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
		const bool bNamed = File >= 0 && write(File, Text.Get(), size_t(Text.Length())) == ssize_t(Text.Length());
		if (File >= 0) close(File);
		if (!bNamed) Name.Reset();
	}
	// bDone: nothing of the write is left to put right.
	void End(bool bDone)
	{
		if (bDone && !Name.IsEmpty()) unlinkat(Registry, TCHAR_TO_UTF8(*Name), 0);
		if (Registry >= 0) close(Registry);
		Registry = -1;
	}
};

template <typename FDo>
FString AtFolder(const FString& Root, const FString& Relative, bool bMake, bool bGoneIsDone, FDo&& Do)
{
	FString Leaf;
	int Error = 0;
	const int Folder = OpenFolderOf(Root, Relative, bMake, Leaf, Error);
	if (Folder < 0) return bGoneIsDone && Error == ENOENT ? FString() : FolderRefusal(Error);
	FUnderWay UnderWay(Root, FPaths::GetPath(Relative));
	EnsureHash();
	const FReport Report = Do(Folder, TCHAR_TO_UTF8(*Leaf));
	close(Folder);
	UnderWay.End(Report.NumLeft == 0 && Report.Outcome != EOutcome::Busy);
	const bool bDone = Report.Outcome == EOutcome::Written || Report.Outcome == EOutcome::Superseded || (bGoneIsDone && Report.Outcome == EOutcome::Gone);
	if (bDone && (Report.NumKept > 0 || Report.NumLeft > 0 || Report.Recovered > 0))
		UE_LOG(LogMcpProjectFileWrite, Warning, TEXT("'%s': %s"), *Relative, *Describe(Report));
	return bDone ? FString() : Describe(Report);
}
} // namespace

FString Write(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes)
{
	return AtFolder(Root, Relative, true, false, [&](int Folder, const char* Leaf) {
		return McpFileProtocol::Write(Folder, Leaf, Bytes.GetData(), size_t(Bytes.Num()), McpFileProtocol::EWant::Any, FMcpProjectFileStamp(), 0664);
	});
}

FString Replace(const FString& Root, const FString& Relative, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected, FMcpProjectFileStamp& OutWritten)
{
	const McpFileProtocol::EWant Want = Expected.bValid ? McpFileProtocol::EWant::Expected : McpFileProtocol::EWant::Absent;
	return AtFolder(Root, Relative, !Expected.bValid, false, [&](int Folder, const char* Leaf) {
		const FReport Report = McpFileProtocol::Write(Folder, Leaf, Bytes.GetData(), size_t(Bytes.Num()), Want, Expected, 0664);
		OutWritten = Report.Written;
		return Report;
	});
}

FString Remove(const FString& Root, const FString& Relative, const FMcpProjectFileStamp& Made)
{
	return AtFolder(Root, Relative, false, true, [&](int Folder, const char* Leaf) { return McpFileProtocol::Remove(Folder, Leaf, Made); });
}

FString Read(const FString& Root, const FString& Relative, TArray<uint8>& OutBytes, FMcpProjectFileStamp& OutStamp)
{
	FString Leaf;
	int Error = 0;
	const int Folder = OpenFolderOf(Root, Relative, false, Leaf, Error);
	const int File = Folder >= 0 ? openat(Folder, TCHAR_TO_UTF8(*Leaf), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC) : -1;
	Error = File < 0 && Folder >= 0 ? errno : Error;
	if (Folder >= 0) close(Folder);
	if (File < 0) return Error == ENOENT ? FString() : FolderRefusal(Error);
	EnsureHash();
	bool bPlain = false;
	OutStamp = McpFileProtocol::IdentityOfFile(File, true, &bPlain);
	bool bRead = OutStamp.bValid && OutStamp.Size <= MAX_int32;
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
	return bSame ? FString() : !bPlain ? FString(TEXT("it is not a plain file")) : FString(TEXT("it changed as it was read"));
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
		char Text[1024] = {};
		const int Entry = openat(Registry, TCHAR_TO_UTF8(*Name), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
		const ssize_t Got = Entry >= 0 ? read(Entry, Text, sizeof(Text) - 1) : -1;
		if (Entry >= 0) close(Entry);
		const int Folder = Got >= 0 ? OpenFolderOf(Root, FString(UTF8_TO_TCHAR(Text)) / TEXT("x"), false, Leaf, Error) : -1;
		const FReport Report = Folder >= 0 ? McpFileProtocol::Recover(Folder) : FReport();
		if (Folder >= 0) close(Folder);
		if (Folder >= 0 && Report.NumLeft > 0) UE_LOG(LogMcpProjectFileWrite, Warning, TEXT("'%s': %s"), UTF8_TO_TCHAR(Text), *Describe(Report));
		if (Folder < 0 || (Report.NumLeft == 0 && Report.Outcome != EOutcome::Busy)) unlinkat(Registry, TCHAR_TO_UTF8(*Name), 0);
		Put += Report.Recovered > 0 ? 1 : 0;
	}
	close(Registry);
	return Put;
}
} // namespace McpProjectFilePlatform
#endif
