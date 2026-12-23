#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#if WITH_DEV_AUTOMATION_TESTS && !PLATFORM_WINDOWS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Tests/ProjectFile/McpProjectFileScenarios.h"
#include <sys/file.h>

// The editor stopping in the middle of a write, at every step: what the folder holds at that step is copied aside (each
// file by a second name, so it stays the same file, the writer's own folder with its journal included), the write goes
// on, and the copy is then put right as the editor's next start puts it right. The name must then hold the file that was
// there or the new one, whole (for a removal: the file or nothing), with no folder of the writer's own and nothing kept
// beside it, but for a replaced file made read-only since, which is kept. The last copies go through the registry the
// editor reads at start (Saved/EngineWire/FileOps): one is put right, but not while its write still runs in another
// editor, nor while its folder cannot be opened or is not there (its entry stays); one named by a path that climbs out of
// a folder is not touched.

namespace
{
using namespace McpProjectFileTest;

// Folder as it is now, at Copy: every file by a second name, each of the writer's op folders made again with its files.
bool CopyByLinks(const FString& Folder, const FString& Copy)
{
	IFileManager::Get().DeleteDirectory(*Copy, false, true);
	bool bCopied = IFileManager::Get().MakeDirectory(*Copy, true);
	for (const FString& Name : NamesIn(Folder))
	{
		const FString From = Folder / Name, To = Copy / Name;
		if (!Name.StartsWith(TEXT(".mcp-op-")))
		{
			bCopied = link(TCHAR_TO_UTF8(*From), TCHAR_TO_UTF8(*To)) == 0 && bCopied;
			continue;
		}
		bCopied = mkdir(TCHAR_TO_UTF8(*To), 0700) == 0 && bCopied;
		for (const FString& Inner : NamesIn(From)) bCopied = link(TCHAR_TO_UTF8(*(From / Inner)), TCHAR_TO_UTF8(*(To / Inner))) == 0 && bCopied;
	}
	return bCopied;
}

McpFileProtocol::FReport RecoverAt(const FString& Copy)
{
	const int Folder = open(TCHAR_TO_UTF8(*Copy), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	const McpFileProtocol::FReport Report = Folder >= 0 ? McpFileProtocol::Recover(Folder) : McpFileProtocol::FReport();
	if (Folder >= 0) close(Folder);
	return Report;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpProjectFileStopTest, "EngineWire.Foundation.ProjectFile.Stops",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpProjectFileStopTest::RunTest(const FString&)
{
	const FString Folder = FreshFolder(TEXT("Stops")), Copy = FreshFolder(TEXT("StopsCopy"));
	int32 Stops = 0, LeftWork = 0;
	for (const EScenario Scenario : {EScenario::Replace, EScenario::Create, EScenario::Write, EScenario::Remove})
	{
		FString Error;
		int32 Steps = 0;
		{
			const FMcpProjectFileStamp Stamp = Start(Folder, Scenario);
			FStepHook Hook(-1, nullptr);
			Run(Folder, Scenario, Stamp, Error);
			Steps = Hook.Count;
		}
		for (int32 At = 0; At < Steps; ++At)
		{
			const FMcpProjectFileStamp Stamp = Start(Folder, Scenario);
			FString StepName;
			bool bCopied = false, bReply = false;
			{
				FStepHook Hook(At, [&](const char* Step) { StepName = UTF8_TO_TCHAR(Step); bCopied = CopyByLinks(Folder, Copy); });
				bReply = Run(Folder, Scenario, Stamp, Error);
			}
			const FString What = FString::Printf(TEXT("%s stopped at step %d (%s)"), ScenarioNames[uint8(Scenario)], At, *StepName);
			// Copying by a second name changes the file's change time: a write reading or carrying over the access of the
			// file it replaces at that moment sees it change and refuses, as it must, leaving the name as it was.
			TestTrue(What + TEXT(": the write itself finished, or refused as the copy touched the file it read"),
				bReply || (Error.Contains(TEXT("the access of the file there changed")) && Holds(Folder / Leaf, Initial()) && OpFoldersIn(Folder) == 0));
			if (!TestTrue(What + TEXT(": the folder as it was then is copied"), bCopied)) continue;
			++Stops;
			LeftWork += OpFoldersIn(Copy) > 0 ? 1 : 0;
			const McpFileProtocol::FReport Report = RecoverAt(Copy);
			const bool bInitial = Holds(Copy / Leaf, Initial()), bOurs = Holds(Copy / Leaf, Ours()), bNone = !FPaths::FileExists(Copy / Leaf);
			TestTrue(What + TEXT(": put right with nothing left"), Report.NumLeft == 0 && Report.NumKept == 0 && OpFoldersIn(Copy) == 0);
			if (Scenario == EScenario::Remove) TestTrue(What + TEXT(": the name holds the file or nothing"), bInitial || bNone);
			else if (Scenario == EScenario::Create) TestTrue(What + TEXT(": the name holds the new file whole or nothing"), bOurs || bNone);
			else TestTrue(What + TEXT(": the name holds the file that was there or the new one, whole"), bInitial || bOurs);
			TestEqual(What + TEXT(": nothing else is in the folder"), NamesIn(Copy).Num(), bNone ? 0 : 1);
		}
	}
	AddInfo(FString::Printf(TEXT("%d stops, %d of them with a write under way"), Stops, LeftWork));
	TestTrue(TEXT("many stops came in the middle of a write"), LeftWork > Stops / 3);

	const auto StopAt = [&](EScenario Scenario, const char* Step)
	{
		const FMcpProjectFileStamp Stamp = Start(Folder, Scenario);
		FString Error;
		FStepHook Hook(-1, [&](const char*) { CopyByLinks(Folder, Copy); }, Step);
		Run(Folder, Scenario, Stamp, Error);
	};
	// A write whatever is there, stopped with its file in place, and the file it replaced made read-only by then: that one
	// is not thrown away.
	StopAt(EScenario::Write, "verify");
	const TArray<FString> Beside = NamesIn(Copy);
	TestTrue(TEXT("the file replaced made read-only"), Beside.Num() == 2 && chmod(TCHAR_TO_UTF8(*(Copy / Beside[0] / TEXT("old"))), 0440) == 0);
	TestEqual(TEXT("it is kept"), RecoverAt(Copy).NumKept, 1);
	TestTrue(TEXT("beside the new one"), Holds(Copy / Leaf, Ours()) && OpFoldersIn(Copy) == 0 && AnyHolds(FilesIn(Copy), Initial()));

	// At the editor's start: a write stopped after the file at the name was moved in beside the new bytes, its folder
	// named in the registry. Put back, and the registry's entry goes.
	StopAt(EScenario::Replace, "aside");
	TestTrue(TEXT("a stop with the name empty"), !FPaths::FileExists(Copy / Leaf) && OpFoldersIn(Copy) == 1);
	const FString Registry = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/FileOps"));
	const FString Entry = Registry / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FString Relative = Copy;
	FPaths::MakePathRelativeTo(Relative, *(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())));
	TestTrue(TEXT("named in the registry"), IFileManager::Get().MakeDirectory(*Registry, true) && FFileHelper::SaveStringToFile(Relative, *Entry));
	const auto Untouched = [&] { return !FPaths::FileExists(Copy / Leaf) && OpFoldersIn(Copy) == 1 && FPaths::FileExists(Entry); };
	const int Running = open(TCHAR_TO_UTF8(*Entry), O_RDONLY | O_CLOEXEC);
	TestTrue(TEXT("its write still running in another editor"), Running >= 0 && flock(Running, LOCK_EX | LOCK_NB) == 0);
	McpRecoverProjectWrites();
	TestTrue(TEXT("is left to it"), Untouched());
	if (Running >= 0) close(Running);
	TestTrue(TEXT("the folder closed to this user"), chmod(TCHAR_TO_UTF8(*Copy), 0) == 0);
	McpRecoverProjectWrites();
	TestTrue(TEXT("open again"), chmod(TCHAR_TO_UTF8(*Copy), 0755) == 0);
	TestTrue(TEXT("it is left as it is, and still named"), Untouched());
	const FString Away = Copy + TEXT("Away");
	IFileManager::Get().DeleteDirectory(*Away, false, true);
	TestTrue(TEXT("the folder away for a while"), rename(TCHAR_TO_UTF8(*Copy), TCHAR_TO_UTF8(*Away)) == 0);
	McpRecoverProjectWrites();
	TestTrue(TEXT("and back"), rename(TCHAR_TO_UTF8(*Away), TCHAR_TO_UTF8(*Copy)) == 0);
	TestTrue(TEXT("is still named too"), Untouched());
	McpRecoverProjectWrites();
	TestTrue(TEXT("the file is back at its name"), Holds(Copy / Leaf, Initial()) && OpFoldersIn(Copy) == 0);
	TestFalse(TEXT("and the registry's entry is gone"), FPaths::FileExists(Entry));

	// An entry that climbs out of a folder by ".." is no folder this writer named: nothing there is touched.
	StopAt(EScenario::Replace, "aside");
	TestTrue(TEXT("the same stop again"), !FPaths::FileExists(Copy / Leaf) && OpFoldersIn(Copy) == 1);
	TestTrue(TEXT("named by a path that climbs"), FFileHelper::SaveStringToFile(FPaths::GetPath(Relative) / TEXT("Stops/..") / FPaths::GetCleanFilename(Relative), *Entry));
	McpRecoverProjectWrites();
	TestTrue(TEXT("is left as it is"), !FPaths::FileExists(Copy / Leaf) && OpFoldersIn(Copy) == 1);
	TestFalse(TEXT("and that entry goes too"), FPaths::FileExists(Entry));
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	IFileManager::Get().DeleteDirectory(*Copy, false, true);
	return true;
}
#endif
