#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileCreate.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if !PLATFORM_WINDOWS
#include "Tests/ProjectFile/McpProjectFileTestSupport.h"
#include <sys/stat.h>
#include <unistd.h>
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

	// Where a first file cannot be kept from its name until all of it is written (POSIX: no move or hard link that never
	// replaces a file; Windows: the file made cannot be set to go until then), it is refused and nothing is written.
	const FString First = Folder / TEXT("first.dna");
	FMcpProjectFileStamp Made;
	McpProjectFileOpen::bCannotPlace = true;
	const bool bMade = McpWriteProjectFileStamped(First, TArray<uint8>({'f', 'i', 'r', 's', 't'}), true, Made, Error);
	McpProjectFileOpen::bCannotPlace = false;
	TestTrue(FString::Printf(TEXT("create: refused, nothing written, where a first file cannot be kept from its name (%s)"), *Error), !bMade && !Made.bValid && Files.FileSize(*First) <= 0);
#if !PLATFORM_WINDOWS
	McpProjectFileOpen::bCannotPlace = true;
	const bool bReplacedNone = McpReplaceProjectFile(First, TArray<uint8>({'f'}), FMcpProjectFileStamp(), Made, Error);
	McpProjectFileOpen::bCannotPlace = false;
	TestTrue(TEXT("replace where none is: refused the same way, nothing at the name and nothing left beside it"), !bReplacedNone && !FPaths::FileExists(First) && McpProjectFileTest::Beside(Folder, TEXT("first.dna"), TEXT("mcp-")).Num() == 0);
#endif
	Files.Delete(*First, false, true, true);
	if (!Files.DirectoryExists(*Link)) Files.DeleteDirectory(*Folder, false, true);
	Files.DeleteDirectory(*Outside, false, true);
	return true;
}

#if !PLATFORM_WINDOWS
using namespace McpProjectFileTest;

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

	// No second name can be made for the file before it would go (that name taken here, as on a file system with no hard
	// links): a remove puts it back, a replace keeps it beside the new file, named, and the file at that name stays.
	McpProjectFileOpen::BetweenSteps = [&](const TCHAR* Step, const FString&) { if (FCString::Strcmp(Step, TEXT("checked")) == 0) FFileHelper::SaveArrayToFile(Planted, *(Folder / (Name = NextBeside(TEXT("race.dna"), TEXT("mcp-kept"))))); };
	Fresh(Ours);
	TestTrue(TEXT("remove: refused and put back when no second name can be made"), !McpRemoveProjectFile(File, Kept, Why) && Load(File) == Ours && Load(Folder / Name) == Planted && Why.Contains(TEXT("second name")));
	Files.Delete(*(Folder / Name), false, true, true);
	Fresh(Theirs);
	const bool bNoSpare = McpReplaceProjectFile(File, Ours, Kept, Put, Why);
	const TArray<FString> Unremoved = Beside(Folder, TEXT("race.dna"), TEXT("mcp-aside"));
	TestTrue(TEXT("replace: reported, the new bytes in place and the one that was there kept beside it, named"), !bNoSpare && Load(File) == Ours && Unremoved.Num() == 1 && Load(Folder / Unremoved[0]) == Theirs && Why.Contains(Unremoved[0]) && Load(Folder / Name) == Planted);
	McpProjectFileOpen::BetweenSteps = nullptr;
	for (const FString& Left : Unremoved) Files.Delete(*(Folder / Left), false, true, true);
	Files.Delete(*(Folder / Name), false, true, true);

	// Another program saves over the name right after the new file is put there ("put"), puts its own file at the staged
	// name in its folder before the move ("checked"), or writes the new file once the one that was there is gone ("removed"): the
	// replace reports it, that program's bytes stay at the name, and the file that was there, while still aside, stays
	// beside it, named.
	for (const TCHAR* When : {TEXT("put"), TEXT("checked"), TEXT("removed")})
	{
		Fresh(Theirs);
		const TArray<FString> Before = Beside(Folder, TEXT("race.dna"), TEXT("mcp-aside"));
		McpProjectFileOpen::BetweenSteps = [&, When, Swap = Folder / TEXT("swap.tmp")](const TCHAR* Step, const FString&)
		{
			const TArray<FString> Staged = Beside(Folder, TEXT("race.dna"), TEXT("mcp-new"));
			const bool bStaged = FCString::Strcmp(When, TEXT("checked")) == 0;
			if (FCString::Strcmp(Step, When) != 0 || (bStaged && Staged.Num() != 1)) return;
			if (FCString::Strcmp(When, TEXT("removed")) == 0) FFileHelper::SaveArrayToFile(Planted, *File);
			else if (FFileHelper::SaveArrayToFile(Planted, *Swap)) rename(TCHAR_TO_UTF8(*Swap), TCHAR_TO_UTF8(*(bStaged ? Folder / Staged[0] / TEXT("race.dna") : File)));
		};
		const bool bPutOver = McpReplaceProjectFile(File, Ours, Kept, Put, Why);
		McpProjectFileOpen::BetweenSteps = nullptr;
		TArray<FString> Out = Beside(Folder, TEXT("race.dna"), TEXT("mcp-aside"));
		Out.RemoveAll([&Before](const FString& Each) { return Before.Contains(Each); });
		const bool bAsideKept = FCString::Strcmp(When, TEXT("removed")) == 0 ? Out.Num() == 0 : Out.Num() == 1 && Load(Folder / Out[0]) == Theirs && Why.Contains(Out[0]);
		TestTrue(FString::Printf(TEXT("replace: another program's file at the name at \"%s\" is reported and stays"), When), !bPutOver && Load(File) == Planted && Why.Contains(TEXT("another program changed what is at the name")) && bAsideKept);
		for (const FString& Left : Out) Files.Delete(*(Folder / Left), false, true, true);
	}

	const FMcpProjectFileStamp Unset;

	// Another program writes over the file's first byte in place and sets its write time back: every field of the stamp
	// agrees, its bytes do not, so a replace or remove refuses it and those bytes stay, also when it is done to the file
	// as it is checked aside, and to a file a write made or a replace put there.
	auto Rewrite = [](const FString& Path)
	{
		struct stat Was;
		const int Open = open(TCHAR_TO_UTF8(*Path), O_WRONLY | O_CLOEXEC);
		bool bDone = Open >= 0 && fstat(Open, &Was) == 0 && pwrite(Open, "X", 1, 0) == 1;
#if PLATFORM_APPLE
		const struct timespec Times[2] = {Was.st_atimespec, Was.st_mtimespec};
#else
		const struct timespec Times[2] = {Was.st_atim, Was.st_mtim};
#endif
		bDone = bDone && futimens(Open, Times) == 0;
		if (Open >= 0) close(Open);
		return bDone;
	};
	auto Rewritten = [&] { const TArray<uint8> Now = Load(File); return Now.Num() > 1 && Now[0] == 'X'; };
	Fresh(Theirs);
	TestTrue(TEXT("set up: rewritten in place under the same stamp"), Rewrite(File) && McpStampProjectFile(File) == Kept);
	TestTrue(TEXT("replace: refused when the bytes changed in place under the same stamp, which stay"), !McpReplaceProjectFile(File, Ours, Kept, Put, Why) && Rewritten());
	TestTrue(TEXT("remove: refused when the bytes changed in place under the same stamp, which stay"), !McpRemoveProjectFile(File, Kept, Why) && Rewritten());
	Fresh(Theirs);
	McpProjectFileOpen::BetweenSteps = [&](const TCHAR* Step, const FString& At) { if (FCString::Strcmp(Step, TEXT("checked")) == 0) Rewrite(Folder / At); };
	const bool bRemovedRewritten = McpRemoveProjectFile(File, Kept, Why);
	McpProjectFileOpen::BetweenSteps = nullptr;
	TestTrue(TEXT("remove: refused and put back when the bytes change in place as it is checked aside"), !bRemovedRewritten && Rewritten());
	Files.Delete(*File, false, true, true);
	TestTrue(TEXT("set up: made, then rewritten"), McpWriteProjectFileStamped(File, Theirs, true, Put, Why) && Rewrite(File));
	TestTrue(TEXT("remove: a file this write made, rewritten in place, is not removed"), !McpRemoveProjectFile(File, Put, Why) && Rewritten());
	Fresh(Theirs);
	TestTrue(TEXT("set up: put there, then rewritten"), McpReplaceProjectFile(File, Ours, Kept, Put, Why) && Rewrite(File));
	TestTrue(TEXT("replace: a file a replace put there, rewritten in place, is not put back over"), !McpReplaceProjectFile(File, Theirs, Put, Kept, Why) && Rewritten());

	// A program that had the file open writes to it as its bytes are read to be checked aside ("hashed"): a replace sees
	// it, refuses, and puts it back with what was written, nothing left beside it.
	Fresh(Theirs);
	bool bAppended = false;
	McpProjectFileOpen::BetweenSteps = [&](const TCHAR* Step, const FString&)
	{
		const TArray<FString> Held = Beside(Folder, TEXT("race.dna"), TEXT("mcp-aside"));
		if (bAppended || FCString::Strcmp(Step, TEXT("hashed")) != 0 || Held.Num() != 1) return;
		const int Open = open(TCHAR_TO_UTF8(*(Folder / Held[0])), O_WRONLY | O_APPEND | O_CLOEXEC);
		bAppended = Open >= 0 && write(Open, "late", 4) == 4;
		if (Open >= 0) close(Open);
	};
	const bool bHashedOver = McpReplaceProjectFile(File, Ours, Kept, Put, Why);
	McpProjectFileOpen::BetweenSteps = nullptr;
	TestTrue(FString::Printf(TEXT("replace: refused and put back with what was written as its bytes were checked (%s)"), *Why), bAppended && !bHashedOver && Load(File) == Bytes("theirslate") && Beside(Folder, TEXT("race.dna"), TEXT("mcp-aside")).Num() + Beside(Folder, TEXT("race.dna"), TEXT("mcp-new")).Num() == 0);

	// A program that had the file open writes to it while it is read: the read is refused, so no backup mixes two versions.
	Fresh(Theirs);
	const bool bReadMixed = [&] { FEarlyWriter Writer(File, TEXT("read")); return McpReadProjectFile(File, Read, Put, Why); }();
	TestTrue(TEXT("read: refused, saying the file changed, when an early writer writes while it is read"), !bReadMixed && Why.Contains(TEXT("changed while it was read")) && Load(File) == Bytes("theirslate"));

	// A first file is written under a name of its own and put at the name only where none is: the name shows nothing while
	// the bytes go in, and a file put there meanwhile stays, the staged one gone.
	bool bShownEarly = true;
	Files.Delete(*File, false, true, true);
	McpProjectFileOpen::BetweenSteps = [&](const TCHAR* Step, const FString& At) { if (FCString::Strcmp(Step, TEXT("staged")) == 0) bShownEarly = FPaths::FileExists(File) || Load(Folder / At) != Ours; };
	TestTrue(TEXT("create: put at the name, which showed nothing while it was written"), McpReplaceProjectFile(File, Ours, Unset, Put, Why) && !bShownEarly && Load(File) == Ours && Put == McpStampProjectFile(File));
	Files.Delete(*File, false, true, true);
	McpProjectFileOpen::BetweenSteps = [&](const TCHAR* Step, const FString&) { if (FCString::Strcmp(Step, TEXT("staged")) == 0) FFileHelper::SaveArrayToFile(Planted, *File); };
	TestTrue(TEXT("create: refused when a file is put at the name meanwhile, which stays"), !McpReplaceProjectFile(File, Ours, Unset, Put, Why) && Load(File) == Planted && Why.Contains(TEXT("a file was put there")));
	McpProjectFileOpen::BetweenSteps = nullptr;
	TestEqual(TEXT("create: the staged file is gone"), Beside(Folder, TEXT("race.dna"), TEXT("mcp-new")).Num(), 0);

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
#endif
#endif
