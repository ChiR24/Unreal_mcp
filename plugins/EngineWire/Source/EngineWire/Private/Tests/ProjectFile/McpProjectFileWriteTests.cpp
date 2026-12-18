#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if !PLATFORM_WINDOWS
#include "Foundation/BridgeHelpers/Security/McpProjectFileOpen.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if PLATFORM_LINUX
#include <sys/xattr.h>
#endif
#endif

// The checked writer refuses a file whose folder is a link out of the project, which is what a link made after the
// resolver's check looks like by the time the write runs (the resolver itself would refuse a link already there).

namespace
{
// A folder link at Link to Target: a junction on Windows (no privilege needed), a symbolic link elsewhere.
bool MakeFolderLink(const FString& Link, const FString& Target)
{
#if PLATFORM_WINDOWS
	int32 Code = -1;
	const FString Args = FString::Printf(TEXT("/c mklink /J \"%s\" \"%s\""),
		*Link.Replace(TEXT("/"), TEXT("\\")), *Target.Replace(TEXT("/"), TEXT("\\")));
	return FPlatformProcess::ExecProcess(TEXT("cmd.exe"), *Args, &Code, nullptr, nullptr) && Code == 0;
#else
	return symlink(TCHAR_TO_UTF8(*Target), TCHAR_TO_UTF8(*Link)) == 0;
#endif
}

// Removes the link itself, never what it points at.
void RemoveFolderLink(const FString& Link)
{
#if PLATFORM_WINDOWS
	IFileManager::Get().DeleteDirectory(*Link, false, false);
#else
	unlink(TCHAR_TO_UTF8(*Link));
#endif
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpProjectFileWriteTest,
	"EngineWire.Foundation.ProjectFileWrite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpProjectFileWriteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IFileManager& Files = IFileManager::Get();
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("McpFileWriteTest"));
	const FString Outside = FPaths::ConvertRelativePathToFull(FPlatformProcess::UserTempDir()) / TEXT("McpFileWriteOutside");
	const FString Link = Folder / TEXT("Link");
	RemoveFolderLink(Link); // what an earlier run left
	Files.DeleteDirectory(*Outside, false, true);
	Files.MakeDirectory(*Outside, true);

	FString Error, Read;
	TestTrue(TEXT("control: a file in a new folder inside the project is written"), McpWriteProjectText(Folder / TEXT("New/plain.txt"), TEXT("plain"), Error));
	TestTrue(TEXT("control: it holds the text"), FFileHelper::LoadFileToString(Read, *(Folder / TEXT("New/plain.txt"))) && Read == TEXT("plain"));
	TestTrue(TEXT("control: it is overwritten, not appended to"),
		McpWriteProjectText(Folder / TEXT("New/plain.txt"), TEXT("p"), Error)
			&& FFileHelper::LoadFileToString(Read, *(Folder / TEXT("New/plain.txt"))) && Read == TEXT("p"));
	TestFalse(TEXT("a file outside the project is refused"), McpWriteProjectText(Outside / TEXT("direct.txt"), TEXT("x"), Error));
	TestFalse(TEXT("nothing was written there"), FPaths::FileExists(Outside / TEXT("direct.txt")));

	if (TestTrue(TEXT("a folder link out of the project is made"), MakeFolderLink(Link, Outside)))
	{
		TestFalse(TEXT("a file under the link is refused"), McpWriteProjectText(Link / TEXT("escaped.txt"), TEXT("x"), Error));
		TestTrue(TEXT("the refusal names the link"), Error.Contains(TEXT("link")));
		TestFalse(TEXT("nothing reached the folder the link points at"), FPaths::FileExists(Outside / TEXT("escaped.txt")));
		RemoveFolderLink(Link);
	}
	if (!Files.DirectoryExists(*Link)) Files.DeleteDirectory(*Folder, false, true);
	Files.DeleteDirectory(*Outside, false, true);
	return true;
}

#if !PLATFORM_WINDOWS
namespace
{
TArray<uint8> Bytes(const char* Text) { return TArray<uint8>(reinterpret_cast<const uint8*>(Text), int32(FCStringAnsi::Strlen(Text))); }

TArray<uint8> Load(const FString& File)
{
	TArray<uint8> Out;
	FFileHelper::LoadFileToArray(Out, *File, FILEREAD_Silent);
	return Out;
}

// The names beside Leaf in Folder that start with ".<Leaf>.<Kind>" (what a replace or remove left there).
TArray<FString> Beside(const FString& Folder, const FString& Leaf, const TCHAR* Kind)
{
	TArray<FString> Out;
	const FString Prefix = FString::Printf(TEXT(".%s.%s"), *Leaf, Kind);
	IFileManager::Get().IterateDirectory(*Folder, [&Out, &Prefix](const TCHAR* Path, bool bFolder)
	{
		if (!bFolder && FPaths::GetCleanFilename(Path).StartsWith(Prefix)) Out.Add(FPaths::GetCleanFilename(Path));
		return true;
	});
	return Out;
}

// Another program that opened the file before a step began, and appends to it when the step reaches When.
struct FEarlyWriter
{
	int File = -1;
	FEarlyWriter(const FString& Path, const TCHAR* When)
	{
		File = open(TCHAR_TO_UTF8(*Path), O_WRONLY | O_APPEND | O_CLOEXEC);
		McpProjectFileOpen::BetweenSteps = [this, When](const TCHAR* Step, const FString&)
		{
			if (File >= 0 && FCString::Strcmp(Step, When) == 0) (void)!write(File, "late", 4);
		};
	}
	~FEarlyWriter()
	{
		McpProjectFileOpen::BetweenSteps = nullptr;
		if (File >= 0) close(File);
	}
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpProjectFileRacesTest,
	"EngineWire.Foundation.ProjectFileRaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The read, replace and remove steps with another program acting between them: at a name beside the file, at the
// file's own name, and through a descriptor it opened before the step began. Nothing another program wrote is replaced or lost.
bool FMcpProjectFileRacesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IFileManager& Files = IFileManager::Get();
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("McpFileRaceTest"));
	const FString File = Folder / TEXT("race.dna");
	Files.DeleteDirectory(*Folder, false, true);
	const TArray<uint8> Theirs = Bytes("theirs"), Ours = Bytes("ours"), Planted = Bytes("planted");
	FString Why, Name;
	FMcpProjectFileStamp Kept, Put;
	TArray<uint8> Read;
	auto Fresh = [&](const TArray<uint8>& Content)
	{
		Files.Delete(*File, false, true, true);
		TestTrue(TEXT("set up"), McpWriteProjectFile(File, Content, Why) && McpReadProjectFile(File, Read, Kept, Why) && Kept.bValid);
	};
	auto Plant = [&](const TCHAR* When, const TArray<uint8>& Content)
	{
		McpProjectFileOpen::BetweenSteps = [&, When, Content](const TCHAR* Step, const FString& At)
		{
			if (FCString::Strcmp(Step, When) != 0) return;
			Name = At;
			FFileHelper::SaveArrayToFile(Content, *(FCString::Strcmp(When, TEXT("aside")) == 0 ? Folder / At : File));
		};
	};

	// A file at the name the step moves the file aside to is never replaced: the step is refused, both stay.
	Fresh(Theirs);
	Plant(TEXT("aside"), Planted);
	TestFalse(TEXT("replace: refused when the aside name is taken"), McpReplaceProjectFile(File, Ours, Kept, Put, Why));
	TestTrue(TEXT("replace: the file stays"), Load(File) == Theirs);
	TestTrue(TEXT("replace: the file at the aside name stays"), !Name.IsEmpty() && Load(Folder / Name) == Planted);
	TestEqual(TEXT("replace: no new file is left beside it"), Beside(Folder, TEXT("race.dna"), TEXT("mcp-new")).Num(), 0);
	Files.Delete(*(Folder / Name), false, true, true);
	TestFalse(TEXT("remove: refused when the aside name is taken"), McpRemoveProjectFile(File, Kept, Why));
	TestTrue(TEXT("remove: the file and the file at the aside name stay"), Load(File) == Theirs && Load(Folder / Name) == Planted);
	Files.Delete(*(Folder / Name), false, true, true);

	// A file put at the name while the file there is checked is never replaced: the replace is refused, and the file
	// that was there is kept beside it, named.
	Fresh(Theirs);
	Name.Reset();
	Plant(TEXT("checked"), Planted);
	TestFalse(TEXT("replace: refused when a file is put at the name meanwhile"), McpReplaceProjectFile(File, Ours, Kept, Put, Why));
	TestTrue(TEXT("replace: the file put there stays"), Load(File) == Planted);
	TestTrue(TEXT("replace: the one that was there is kept beside it, named"), !Name.IsEmpty() && Load(Folder / Name) == Theirs && Why.Contains(Name));
	TestFalse(TEXT("replace: nothing is stamped as put"), Put.bValid);
	Files.Delete(*(Folder / Name), false, true, true);

	// A file another program puts at the aside name after the check (a new file moved over it) is never moved or removed
	// for the one that was there: a remove is refused and a replace reported, and that file stays, named.
	McpProjectFileOpen::BetweenSteps = [&, Swap = Folder / TEXT("swap.tmp")](const TCHAR* Step, const FString& At) { if (FCString::Strcmp(Step, TEXT("checked")) == 0 && FFileHelper::SaveArrayToFile(Planted, *Swap)) Name = rename(TCHAR_TO_UTF8(*Swap), TCHAR_TO_UTF8(*(Folder / At))) == 0 ? At : FString(); };
	Fresh(Theirs);
	TestTrue(TEXT("remove: refused when a file is put at the aside name, which stays"), !McpRemoveProjectFile(File, Kept, Why) && !Name.IsEmpty() && Load(Folder / Name) == Planted && Why.Contains(Name));
	Files.Delete(*(Folder / Name), false, true, true);
	Fresh(Theirs);
	TestTrue(TEXT("replace: reported when a file is put at the aside name, which stays"), !McpReplaceProjectFile(File, Ours, Kept, Put, Why) && Load(File) == Ours && Load(Folder / Name) == Planted && Why.Contains(Name));
	McpProjectFileOpen::BetweenSteps = nullptr;
	Files.Delete(*(Folder / Name), false, true, true);

	// A program that had the file open writes to it after it was checked: a remove puts it back, a replace keeps it beside
	// the new file, named, and a write as the file is removed is kept beside it, named (a second name it got first).
	Fresh(Ours);
	{
		FEarlyWriter Writer(File, TEXT("checked"));
		TestFalse(TEXT("remove: refused when an early writer writes after the check"), McpRemoveProjectFile(File, Kept, Why));
	}
	TestTrue(TEXT("remove: the file is put back with what it wrote"), Load(File) == Bytes("ourslate"));
	Fresh(Theirs);
	{
		FEarlyWriter Writer(File, TEXT("checked"));
		TestFalse(TEXT("replace: reported when an early writer writes after the check"), McpReplaceProjectFile(File, Ours, Kept, Put, Why));
	}
	const TArray<FString> Aside = Beside(Folder, TEXT("race.dna"), TEXT("mcp-aside"));
	TestTrue(TEXT("replace: the new bytes are in place and stamped"), Load(File) == Ours && Put.bValid && Put == McpStampProjectFile(File));
	TestTrue(TEXT("replace: what the early writer wrote is kept beside it, named"), Aside.Num() == 1 && Load(Folder / Aside[0]) == Bytes("theirslate") && Why.Contains(Aside[0]));
	for (const FString& Left : Aside) Files.Delete(*(Folder / Left), false, true, true);
	Fresh(Ours);
	{
		FEarlyWriter Writer(File, TEXT("removed"));
		TestFalse(TEXT("remove: reported when an early writer writes as the file goes"), McpRemoveProjectFile(File, Kept, Why));
	}
	const TArray<FString> Copied = Beside(Folder, TEXT("race.dna"), TEXT("mcp-kept"));
	TestFalse(TEXT("remove: the file is removed"), FPaths::FileExists(File));
	TestTrue(TEXT("remove: what the early writer wrote is kept beside it, named"), Copied.Num() == 1 && Load(Folder / Copied[0]) == Bytes("ourslate") && Why.Contains(Copied[0]));

	// A program that had the file open writes to it while it is read: the read is refused, so no backup mixes two versions.
	Fresh(Theirs);
	const bool bReadMixed = [&] { FEarlyWriter Writer(File, TEXT("read")); return McpReadProjectFile(File, Read, Put, Why); }();
	TestTrue(TEXT("read: refused, saying the file changed, when an early writer writes while it is read"), !bReadMixed && Why.Contains(TEXT("changed while it was read")) && Load(File) == Bytes("theirslate"));

	// Without another program the steps leave nothing beside the file.
	Files.DeleteDirectory(*Folder, false, true);
	Fresh(Theirs);
	TestTrue(TEXT("control: replaced"), McpReplaceProjectFile(File, Ours, Kept, Put, Why) && Load(File) == Ours);
	TestTrue(TEXT("control: removed"), McpRemoveProjectFile(File, Put, Why) && !FPaths::FileExists(File));
	TestEqual(TEXT("control: nothing left beside it"), Beside(Folder, TEXT("race.dna"), TEXT("mcp-")).Num(), 0);
	McpProjectFileOpen::BetweenSteps = nullptr;
	Files.DeleteDirectory(*Folder, false, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpProjectFileAccessTest,
	"EngineWire.Foundation.ProjectFileAccess",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A replace keeps who may read the file, works at the longest name a folder takes, never removes a file it did not
// make, and a pipe at the name is refused without waiting on it.
bool FMcpProjectFileAccessTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IFileManager& Files = IFileManager::Get();
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("McpFileAccessTest"));
	const FString File = Folder / TEXT("kept.dna");
	Files.DeleteDirectory(*Folder, false, true);
	const TArray<uint8> Theirs = Bytes("theirs"), Ours = Bytes("ours");
	FString Why;
	FMcpProjectFileStamp Kept, Put;
	TArray<uint8> Read;
	struct stat Stat;
	for (const mode_t Mode : {mode_t(0600), mode_t(0640)})
	{
		TestTrue(TEXT("set up"), McpWriteProjectFile(File, Theirs, Why) && chmod(TCHAR_TO_UTF8(*File), Mode) == 0 && McpReadProjectFile(File, Read, Kept, Why));
		const bool bPut = McpReplaceProjectFile(File, Ours, Kept, Put, Why);
		TestTrue(Mode == 0600 ? TEXT("mode 600 is kept by the new bytes") : TEXT("mode 640 is kept by the new bytes"), bPut && Load(File) == Ours && stat(TCHAR_TO_UTF8(*File), &Stat) == 0 && (Stat.st_mode & 07777) == Mode);
	}
#if PLATFORM_LINUX
	// An access list naming one more user (version 2; owner rw, user 1234 r, group r, mask r, others none).
	TArray<uint8> Acl, After;
	auto Add = [&Acl](uint32 Value, int32 Size) { for (int32 Byte = 0; Byte < Size; ++Byte) Acl.Add(uint8(Value >> (8 * Byte))); };
	Add(2, 4);
	const uint32 Entries[5][3] = {{1, 6, ~0u}, {2, 4, 1234}, {4, 4, ~0u}, {16, 4, ~0u}, {32, 0, ~0u}};
	for (const uint32* Entry : {Entries[0], Entries[1], Entries[2], Entries[3], Entries[4]})
	{
		Add(Entry[0], 2);
		Add(Entry[1], 2);
		Add(Entry[2], 4);
	}
	TestTrue(TEXT("set up"), McpWriteProjectFile(File, Theirs, Why));
	if (setxattr(TCHAR_TO_UTF8(*File), "system.posix_acl_access", Acl.GetData(), Acl.Num(), 0) != 0) AddInfo(TEXT("this file system keeps no access lists"));
	else
	{
		TestTrue(TEXT("set up"), McpReadProjectFile(File, Read, Kept, Why));
		const bool bPut = McpReplaceProjectFile(File, Ours, Kept, Put, Why);
		After.SetNumZeroed(Acl.Num() + 64);
		const ssize_t Got = bPut ? getxattr(TCHAR_TO_UTF8(*File), "system.posix_acl_access", After.GetData(), After.Num()) : -1;
		After.SetNum(FMath::Max(0, int32(Got)));
		TestTrue(TEXT("the access list is kept by the new bytes"), bPut && Load(File) == Ours && After == Acl);
		// A file with no list of its own, in a folder whose default list names user 1234: the new bytes take none from it.
		const FString Plain = Folder / TEXT("plain.dna");
		const bool bDefault = setxattr(TCHAR_TO_UTF8(*Folder), "system.posix_acl_default", Acl.GetData(), Acl.Num(), 0) == 0 && McpWriteProjectFile(Plain, Theirs, Why);
		TestTrue(TEXT("set up"), bDefault && removexattr(TCHAR_TO_UTF8(*Plain), "system.posix_acl_access") == 0 && chmod(TCHAR_TO_UTF8(*Plain), 0640) == 0 && McpReadProjectFile(Plain, Read, Kept, Why));
		const bool bPlain = McpReplaceProjectFile(Plain, Ours, Kept, Put, Why) && Load(Plain) == Ours && stat(TCHAR_TO_UTF8(*Plain), &Stat) == 0 && (Stat.st_mode & 07777) == 0640;
		TestTrue(FString::Printf(TEXT("no access list is passed down to the new bytes (%s)"), *Why), bPlain && getxattr(TCHAR_TO_UTF8(*Plain), "system.posix_acl_access", nullptr, 0) < 0 && errno == ENODATA);
		removexattr(TCHAR_TO_UTF8(*Folder), "system.posix_acl_default");
	}
#endif

	// The longest names a folder takes (255 bytes, one of them in two-byte characters): the names beside them are cut.
	for (const FString& Leaf : {FString::ChrN(251, TEXT('a')) + TEXT(".dna"), FString::ChrN(125, TCHAR(0xE9)) + TEXT(".dna")})
	{
		const FString Long = Folder / Leaf;
		const bool bSetUp = McpWriteProjectFile(Long, Theirs, Why) && McpReadProjectFile(Long, Read, Kept, Why);
		const bool bReplaced = bSetUp && McpReplaceProjectFile(Long, Ours, Kept, Put, Why) && Load(Long) == Ours;
		TestTrue(FString::Printf(TEXT("a %d-character name is replaced and removed (%s)"), Leaf.Len(), *Why), bReplaced && McpRemoveProjectFile(Long, Put, Why) && !FPaths::FileExists(Long));
	}

	// A file at the name the new bytes would be made at is not this call's: the replace is refused and it stays.
	TestTrue(TEXT("set up"), McpWriteProjectFile(File, Theirs, Why) && McpReadProjectFile(File, Read, Kept, Why));
	FString Next = McpProjectFileOpen::BesideName(TEXT("kept.dna"), TEXT("mcp-new")), Head, Count;
	Next.Split(TEXT("-"), &Head, &Count, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	Next = FString::Printf(TEXT("%s-%lld"), *Head, static_cast<long long>(FCString::Atoi64(*Count) + 1));
	FFileHelper::SaveArrayToFile(Bytes("planted"), *(Folder / Next));
	TestFalse(TEXT("replace: refused when its new file's name is taken"), McpReplaceProjectFile(File, Ours, Kept, Put, Why));
	TestTrue(TEXT("replace: the file there and the file at that name stay"), Load(File) == Theirs && Load(Folder / Next) == Bytes("planted"));

	// A pipe at the name is refused through what was opened, never waited on.
	const FString Pipe = Folder / TEXT("pipe.dna");
	TestTrue(TEXT("set up a pipe"), mkfifo(TCHAR_TO_UTF8(*Pipe), 0600) == 0);
	const double Start = FPlatformTime::Seconds();
	TestFalse(TEXT("read: a pipe is refused"), McpReadProjectFile(Pipe, Read, Kept, Why));
	TestTrue(FString::Printf(TEXT("read: refused as not a plain file (%s)"), *Why), Why.Contains(TEXT("not a plain file")));
	TestFalse(TEXT("write: a pipe no program reads is refused"), McpWriteProjectFile(Pipe, Ours, Why));
	TestTrue(TEXT("neither waited on the pipe"), FPlatformTime::Seconds() - Start < 5.0);
	Files.DeleteDirectory(*Folder, false, true);
	return true;
}
#endif
#endif
