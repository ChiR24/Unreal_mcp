#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if !PLATFORM_WINDOWS
#include "Tests/ProjectFile/McpProjectFileTestSupport.h"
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
// file's own name, and through a descriptor it opened before the step began. Nothing another program wrote is replaced
// or lost. A replace runs twice: swapping the new file in as one step, then as on a file system that cannot swap.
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
	// Planted written at the name the step gives (bBeside) or at the file's own name when the step reaches When: by a
	// new file moved over it (bMove, as another program's save does), else written there.
	auto Plant = [&](const TCHAR* When, bool bBeside, bool bMove)
	{
		Name.Reset();
		McpProjectFileOpen::BetweenSteps = [&, When, bBeside, bMove, Swap = Folder / TEXT("swap.tmp")](const TCHAR* Step, const FString& At)
		{
			if (FCString::Strcmp(Step, When) != 0) return;
			Name = bBeside ? At : FString();
			const FString Target = bBeside ? Folder / At : File;
			if (!FFileHelper::SaveArrayToFile(Planted, *(bMove ? Swap : Target)) || (bMove && rename(TCHAR_TO_UTF8(*Swap), TCHAR_TO_UTF8(*Target)) != 0)) Name = TEXT("(not planted)");
		};
	};
	auto Left = [&](const TCHAR* Kind) { return Beside(Folder, TEXT("race.dna"), Kind); };
	auto Clear = [&] { McpProjectFileOpen::BetweenSteps = nullptr; for (const FString& Each : Left(TEXT("mcp-"))) Files.Delete(*(Folder / Each), false, true, true); };

	// A remove: a file at the name it moves the file aside to is never replaced (refused, both stay); one put there
	// after the check (a new file moved over it) is never removed for the one that was there (refused, it stays, named).
	Fresh(Theirs);
	Plant(TEXT("aside"), true, false);
	TestTrue(TEXT("remove: refused when the aside name is taken, the file and the file at that name stay"), !McpRemoveProjectFile(File, Kept, Why) && Load(File) == Theirs && !Name.IsEmpty() && Load(Folder / Name) == Planted);
	Clear();
	Fresh(Theirs);
	Plant(TEXT("checked"), true, true);
	TestTrue(TEXT("remove: refused when a file is put at the aside name, which stays, named"), !McpRemoveProjectFile(File, Kept, Why) && Load(Folder / Name) == Planted && Why.Contains(Name));
	Clear();

	for (const bool bNoSwap : {false, true})
	{
		McpProjectFileOpen::bCannotSwap = bNoSwap;
		const TCHAR* const Kind = bNoSwap ? TEXT("mcp-aside") : TEXT("mcp-swap");
		const FString Mode = bNoSwap ? TEXT("replace (no swap): ") : TEXT("replace: ");
		auto Says = [&Mode](const TCHAR* Text) { return Mode + Text; };

		// A file put at the name (a new file moved over it) while the new bytes get their access is never replaced: the
		// replace is refused, that file stays, and nothing is left beside it.
		Fresh(Theirs);
		Plant(TEXT("access"), false, true);
		TestTrue(Says(TEXT("refused when a file is put at the name meanwhile, which stays, nothing left beside it")), !McpReplaceProjectFile(File, Ours, Kept, Put, Why) && Name.IsEmpty() && Load(File) == Planted && !Put.bValid && Left(TEXT("mcp-")).Num() == 0);
		Clear();
		if (bNoSwap)
		{
			// Moved aside first: a file at the aside name stays; a file put at the name once it is empty stays there, and
			// the one that was there is kept beside it, named.
			Fresh(Theirs);
			Plant(TEXT("aside"), true, false);
			TestTrue(Says(TEXT("refused when the aside name is taken, the file and the file at that name stay")), !McpReplaceProjectFile(File, Ours, Kept, Put, Why) && Load(File) == Theirs && Load(Folder / Name) == Planted && Left(TEXT("mcp-swap")).Num() == 0);
			Clear();
			Fresh(Theirs);
			Plant(TEXT("checked"), false, false);
			const bool bTaken = !McpReplaceProjectFile(File, Ours, Kept, Put, Why);
			const TArray<FString> Was = Left(TEXT("mcp-aside"));
			TestTrue(Says(TEXT("refused when a file is put at the empty name, which stays, the one that was there kept beside it, named")), bTaken && Load(File) == Planted && Was.Num() == 1 && Load(Folder / Was[0]) == Theirs && Why.Contains(Was[0]));
			Clear();
		}

		// A file another program puts at the name the file replaced is at, after the check, is never removed for it: the
		// replace is reported and that file stays, named.
		Fresh(Theirs);
		Plant(TEXT("checked"), true, true);
		TestTrue(Says(TEXT("reported when a file is put at the name the replaced file is at, which stays, named")), !McpReplaceProjectFile(File, Ours, Kept, Put, Why) && Load(File) == Ours && Load(Folder / Name) == Planted && Why.Contains(Name));
		Clear();

		// A program that had the file open writes to it after the check: what it wrote is kept beside the new bytes, named.
		Fresh(Theirs);
		{
			FEarlyWriter Writer(File, TEXT("checked"));
			TestFalse(Says(TEXT("reported when an early writer writes after the check")), McpReplaceProjectFile(File, Ours, Kept, Put, Why));
		}
		const TArray<FString> Late = Left(Kind);
		TestTrue(Says(TEXT("the new bytes are in place and stamped")), Load(File) == Ours && Put.bValid && Put == McpStampProjectFile(File));
		TestTrue(Says(TEXT("what the early writer wrote is kept beside it, named")), Late.Num() == 1 && Load(Folder / Late[0]) == Bytes("theirslate") && Why.Contains(Late[0]));
		Clear();

		// No second name can be made for the file replaced before it would go (that name taken here, as on a file system
		// with no hard links): reported, the new bytes in place and the one that was there kept beside it, named.
		McpProjectFileOpen::BetweenSteps = [&](const TCHAR* Step, const FString&) { if (FCString::Strcmp(Step, TEXT("checked")) == 0) FFileHelper::SaveArrayToFile(Planted, *(Folder / (Name = NextBeside(TEXT("race.dna"), TEXT("mcp-kept"))))); };
		Fresh(Theirs);
		const bool bNoSpare = McpReplaceProjectFile(File, Ours, Kept, Put, Why);
		const TArray<FString> Unremoved = Left(Kind);
		TestTrue(Says(TEXT("reported with no second name, the new bytes in place, the one that was there kept beside it, named")), !bNoSpare && Load(File) == Ours && Unremoved.Num() == 1 && Load(Folder / Unremoved[0]) == Theirs && Why.Contains(Unremoved[0]) && Load(Folder / Name) == Planted);
		Clear();

		// Without another program: replaced, nothing left beside it; swapped in, the name names a file at every step.
		Fresh(Theirs);
		bool bAlwaysThere = true;
		McpProjectFileOpen::BetweenSteps = [&](const TCHAR*, const FString&) { bAlwaysThere &= FPaths::FileExists(File); };
		TestTrue(Says(TEXT("control: replaced, nothing left beside it")), McpReplaceProjectFile(File, Ours, Kept, Put, Why) && Load(File) == Ours && Left(TEXT("mcp-")).Num() == 0);
		TestTrue(Says(bNoSwap ? TEXT("control: the name held no file once it was moved aside") : TEXT("control: the name held a file at every step")), bAlwaysThere != bNoSwap);
		Clear();
	}
	McpProjectFileOpen::bCannotSwap = false;

	// A program that had the file open writes to it after it was checked: a remove puts it back; a write as the file is
	// removed is kept beside it, named (a second name it got first); with no second name it is refused and put back.
	Fresh(Ours);
	{
		FEarlyWriter Writer(File, TEXT("checked"));
		TestFalse(TEXT("remove: refused when an early writer writes after the check"), McpRemoveProjectFile(File, Kept, Why));
	}
	TestTrue(TEXT("remove: the file is put back with what it wrote"), Load(File) == Bytes("ourslate"));
	Fresh(Ours);
	{
		FEarlyWriter Writer(File, TEXT("removed"));
		TestFalse(TEXT("remove: reported when an early writer writes as the file goes"), McpRemoveProjectFile(File, Kept, Why));
	}
	const TArray<FString> Copied = Left(TEXT("mcp-kept"));
	TestFalse(TEXT("remove: the file is removed"), FPaths::FileExists(File));
	TestTrue(TEXT("remove: what the early writer wrote is kept beside it, named"), Copied.Num() == 1 && Load(Folder / Copied[0]) == Bytes("ourslate") && Why.Contains(Copied[0]));
	Clear();
	McpProjectFileOpen::BetweenSteps = [&](const TCHAR* Step, const FString&) { if (FCString::Strcmp(Step, TEXT("checked")) == 0) FFileHelper::SaveArrayToFile(Planted, *(Folder / (Name = NextBeside(TEXT("race.dna"), TEXT("mcp-kept"))))); };
	Fresh(Ours);
	TestTrue(TEXT("remove: refused and put back when no second name can be made"), !McpRemoveProjectFile(File, Kept, Why) && Load(File) == Ours && Load(Folder / Name) == Planted && Why.Contains(TEXT("second name")));
	Clear();

	// A program that had the file open writes to it while it is read: the read is refused, so no backup mixes two versions.
	Fresh(Theirs);
	const bool bReadMixed = [&] { FEarlyWriter Writer(File, TEXT("read")); return McpReadProjectFile(File, Read, Put, Why); }();
	TestTrue(TEXT("read: refused, saying the file changed, when an early writer writes while it is read"), !bReadMixed && Why.Contains(TEXT("changed while it was read")) && Load(File) == Bytes("theirslate"));

	// Without another program a remove leaves nothing beside the file.
	Files.DeleteDirectory(*Folder, false, true);
	Fresh(Theirs);
	TestTrue(TEXT("control: removed"), McpRemoveProjectFile(File, Kept, Why) && !FPaths::FileExists(File) && Left(TEXT("mcp-")).Num() == 0);
	McpProjectFileOpen::BetweenSteps = nullptr;
	Files.DeleteDirectory(*Folder, false, true);
	return true;
}
#endif
#endif
