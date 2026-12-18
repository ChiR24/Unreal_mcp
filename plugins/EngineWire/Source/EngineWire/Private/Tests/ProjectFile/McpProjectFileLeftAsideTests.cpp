// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#if WITH_DEV_AUTOMATION_TESTS && !PLATFORM_WINDOWS
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpProjectFileLock.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Tests/ProjectFile/McpProjectFileTestSupport.h"
#include <stdio.h>

using namespace McpProjectFileTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpProjectFileLeftAsideTest,
	"EngineWire.Foundation.ProjectFileLeftAside",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A replace that stopped half way (the editor stopped after moving the file aside, before putting its new file there)
// left both beside the name (the new file in a folder of its own), named by a process no longer running and numbered
// alike: the next replace puts the file back first, removes the new file and its folder, says so and writes nothing.
// Not while a running process (this one) has a file aside from that name, not for a file aside with no new file of its
// replace beside it (a finished replace's leftover, or one beside a first file's new file, numbered apart), never for
// another name whose names beside it could be a long name's, and never while another replace or remove in the folder runs.
bool FMcpProjectFileLeftAsideTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IFileManager& Files = IFileManager::Get();
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("McpFileLeftAsideTest"));
	const FString File = Folder / TEXT("race.dna");
	Files.DeleteDirectory(*Folder, false, true);
	const TArray<uint8> Theirs = Bytes("theirs"), Ours = Bytes("ours"), Planted = Bytes("planted");
	const FMcpProjectFileStamp Unset;
	FMcpProjectFileStamp Put;
	FString Why;
	auto Fresh = [&]
	{
		Files.Delete(*File, false, true, true);
		TestTrue(TEXT("set up"), McpWriteProjectFile(File, Theirs, Why));
	};
	auto Stop = [&](const FString& Path, const FString& Leaf)
	{
		const FString Aside = FPaths::GetPath(Path) / McpProjectFileOpen::BesideWith(Leaf, TEXT(".mcp-aside-2147483647-1"));
		const FString New = FPaths::GetPath(Path) / McpProjectFileOpen::BesideWith(Leaf, TEXT(".mcp-new-2147483647-1"));
		return TPair<FString, FString>(Aside, rename(TCHAR_TO_UTF8(*Path), TCHAR_TO_UTF8(*Aside)) == 0 && FFileHelper::SaveArrayToFile(Bytes("half"), *(New / Leaf)) ? New : FString());
	};
	const FString Running = Folder / FString::Printf(TEXT(".race.dna.mcp-aside-%u-999999"), uint32(FPlatformProcess::GetCurrentProcessId()));
	Fresh();
	TPair<FString, FString> Left = Stop(File, TEXT("race.dna"));
	TestTrue(TEXT("replace: the file a stopped replace left aside is put back first, its new file and folder removed, and said so"), !McpReplaceProjectFile(File, Ours, Unset, Put, Why) && Load(File) == Theirs && !FPaths::FileExists(Left.Key) && !Files.DirectoryExists(*Left.Value) && Why.Contains(FPaths::GetCleanFilename(Left.Key)));
	Left = Stop(File, TEXT("race.dna"));
	FFileHelper::SaveArrayToFile(Planted, *Running);
	TestTrue(TEXT("replace: nothing put back while a running process has a file aside from the name"), McpReplaceProjectFile(File, Ours, Unset, Put, Why) && Load(File) == Ours && Load(Left.Key) == Theirs && Load(Running) == Planted);
	for (const FString& Gone : {File, Running}) Files.Delete(*Gone, false, true, true);
	Files.DeleteDirectory(*Left.Value, false, true);
	TestTrue(TEXT("replace: a file aside with no new file of its replace beside it is left, and the new bytes put there"), McpReplaceProjectFile(File, Ours, Unset, Put, Why) && Load(File) == Ours && Load(Left.Key) == Theirs);
	Files.Delete(*Left.Key, false, true, true);
	// The process left a file aside from a replace that failed, then stopped as it wrote a first file at the emptied name:
	// that first file's new file is numbered apart, so the file aside is not put back for it.
	Fresh();
	Left = Stop(File, TEXT("race.dna"));
	Files.DeleteDirectory(*Left.Value, false, true);
	const FString FirstNew = Folder / TEXT(".race.dna.mcp-new-2147483647-2");
	FFileHelper::SaveArrayToFile(Bytes("half"), *FirstNew);
	TestTrue(FString::Printf(TEXT("replace: a file aside is not put back for a first file's new file of the same process (%s)"), *Why), McpReplaceProjectFile(File, Ours, Unset, Put, Why) && Load(File) == Ours && Load(Left.Key) == Theirs);
	for (const FString& Gone : {File, Left.Key, FirstNew}) Files.Delete(*Gone, false, true, true);

	// Two long names that share what is kept of them, and a name that ends as a cut long name does (what is kept of it,
	// "~" and 16 hex digits): none shares the names beside another, so one's leftover is never put back at another.
	const FString Shared = FString::ChrN(240, TEXT('p')), LongA = Folder / (Shared + TEXT("-a.dna")), LongB = Folder / (Shared + TEXT("-b.dna"));
	const FString Tail = TEXT(".mcp-aside-2147483647-1"), CutA = McpProjectFileOpen::BesideWith(Shared + TEXT("-a.dna"), Tail);
	const FString Marked = CutA.Mid(1, CutA.Len() - 1 - Tail.Len());
	TestTrue(TEXT("a name ending as a cut long name's mark has names beside it of its own"), McpProjectFileOpen::BesideWith(Marked, Tail) != CutA);
	TestTrue(TEXT("set up"), McpWriteProjectFile(LongA, Theirs, Why));
	Left = Stop(LongA, Shared + TEXT("-a.dna"));
	TestTrue(TEXT("replace: another long name's leftover is never put back at this one"), McpReplaceProjectFile(LongB, Ours, Unset, Put, Why) && Load(LongB) == Ours && Load(Left.Key) == Theirs && !FPaths::FileExists(LongA));
	const FString MarkedNew = Folder / McpProjectFileOpen::BesideWith(Marked, TEXT(".mcp-new-2147483647-1"));
	FFileHelper::SaveArrayToFile(Bytes("half"), *(MarkedNew / Marked));
	TestTrue(FString::Printf(TEXT("replace: a long name's leftover is never put back at a name ending as its mark (%s)"), *Why), McpReplaceProjectFile(Folder / Marked, Ours, Unset, Put, Why) && Load(Folder / Marked) == Ours && Load(Left.Key) == Theirs && !FPaths::FileExists(LongA));
	TestTrue(TEXT("replace: a long name's own leftover is put back at it"), !McpReplaceProjectFile(LongA, Ours, Unset, Put, Why) && Load(LongA) == Theirs && !Files.DirectoryExists(*Left.Value));
	for (const FString& Gone : {LongA, LongB, Folder / Marked}) Files.Delete(*Gone, false, true, true);
	Files.DeleteDirectory(*MarkedNew, false, true);

	// Another program puts a file at the name after a put-back found the leftover ("found") and before it puts it back,
	// and a replace and a remove of that file come then: they wait for the put-back and, waiting too long, are refused,
	// never moving that file aside; the put-back finds it at the name and leaves it, the file aside kept and named.
	Fresh();
	Left = Stop(File, TEXT("race.dna"));
	FString NestedReplace, NestedRemove;
	bool bNested = false;
	McpProjectFileOpen::FolderWait = 0.2;
	McpProjectFileOpen::BetweenSteps = [&](const TCHAR* Step, const FString&)
	{
		if (bNested || FCString::Strcmp(Step, TEXT("found")) != 0) return;
		bNested = true;
		FFileHelper::SaveArrayToFile(Planted, *File);
		const FMcpProjectFileStamp There = McpStampProjectFile(File);
		FMcpProjectFileStamp Wrote;
		McpReplaceProjectFile(File, Ours, There, Wrote, NestedReplace);
		McpRemoveProjectFile(File, There, NestedRemove);
	};
	const bool bPutBack = McpReplaceProjectFile(File, Ours, Unset, Put, Why);
	McpProjectFileOpen::BetweenSteps = nullptr;
	McpProjectFileOpen::FolderWait = 10.0;
	TestTrue(FString::Printf(TEXT("replace and remove: refused while a put-back runs in the folder (%s | %s)"), *NestedReplace, *NestedRemove), bNested && NestedReplace.Contains(TEXT("did not finish in time")) && NestedRemove.Contains(TEXT("did not finish in time")));
	TestTrue(FString::Printf(TEXT("the file put at the name stays, and the put-back leaves it, the file aside kept and named (%s)"), *Why), !bPutBack && Load(File) == Planted && Load(Left.Key) == Theirs && Why.Contains(FPaths::GetCleanFilename(Left.Key)));
	Files.DeleteDirectory(*Folder, false, true);
	return true;
}
#endif
