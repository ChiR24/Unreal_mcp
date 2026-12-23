// Copyright (c) 2025 EngineWire Contributors
#include "Rig/McpRig.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_RIGLOGIC
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Rig/McpRigCompileRecord.h"
#if !PLATFORM_WINDOWS
#include <sys/stat.h>
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRigCompileRecordTest, "EngineWire.Character.RigCompileRecord", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
const FString& RecordsFolder()
{
	static const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/RigCompiles"));
	return Folder;
}

TSet<FString> RecordFolders()
{
	TArray<FString> Names;
	IFileManager::Get().FindFiles(Names, *(RecordsFolder() / TEXT("*")), false, true);
	return TSet<FString>(Names);
}

// The editor stopping now: the record as it stands copied to a folder of its own, which the record's own removal on
// the way out leaves.
FString StopNow(const FString& Name)
{
	const FString Copy = RecordsFolder() / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(RecordsFolder() / Name / TEXT("*")), true, false);
	for (const FString& File : Files) IFileManager::Get().Copy(*(Copy / File), *(RecordsFolder() / Name / File));
	return Copy;
}
} // namespace

// A compile the editor stopped between its writes is put back at the next start as a failed one is: a file it wrote
// over goes back to its kept bytes, a file it made is removed, a write under way whose file reached the name is put
// back (on Windows, where that file is not known beforehand, it is left and named), one that changed nothing needs
// nothing, a file written twice goes back to as kept, and a file another writer put there or changed since stays (even
// one of the very bytes this compile was to write), named, its kept bytes beside the record with a note of whose they
// are; the record stays while that note cannot be written. The kept bytes are this user's alone. While the compile
// still runs, another editor's start leaves it alone.
bool FMcpRigCompileRecordTest::RunTest(const FString&)
{
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Tests/RigRecord"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	McpRig::PutBackUnfinishedCompiles(); // what an earlier editor left, so only this test's record is found below
	const TArray<uint8> Kept = {1, 2, 3, 4}, Ours = {5, 6, 7}, Again = {8, 9}, Theirs = {10, 11, 12, 13, 14};
	const TCHAR* const Names[] = {TEXT("Over.dna"), TEXT("Made.dna"), TEXT("Pending.dna"), TEXT("Untouched.dna"), TEXT("Theirs.dna"), TEXT("Twice.uasset"), TEXT("Alike.dna")};
	FString Why;
	for (const TCHAR* Name : Names)
		if (FCString::Strcmp(Name, TEXT("Made.dna")) != 0) TestTrue(FString::Printf(TEXT("%s there"), Name), McpWriteProjectFile(Dir / Name, Kept, Why));
	McpRig::FKeptFile Over, Made, Pending, Untouched, Changed, First, Second, Alike;
	McpRig::FKeptFile* const Files[] = {&Over, &Made, &Pending, &Untouched, &Changed, &First, &Second, &Alike};
	const TCHAR* const PathOf[] = {Names[0], Names[1], Names[2], Names[3], Names[4], Names[5], Names[5], Names[6]};
	for (int32 Index = 0; Index < 8; ++Index) TestTrue(TEXT("kept"), McpRig::KeepFile(Dir / PathOf[Index], *Files[Index], Why));
	const TSet<FString> Before = RecordFolders();
	FString Copy, Running;
	{
		McpRig::FCompileRecord Record;
		TestTrue(TEXT("recorded"), Record.Begin({&Over, &Made, &Pending, &Untouched, &Changed, &First, &Second, &Alike}, Why));
		const TSet<FString> After = RecordFolders();
		const TArray<FString> NewFolders = After.Difference(Before).Array();
		if (!TestEqual(TEXT("one record folder"), NewFolders.Num(), 1)) return false;
		FMcpProjectFileStamp Stamp;
		// Written and noted: over a file, a first file, and the same file twice (a package the mesh's save wrote again).
		const auto WriteNoted = [&](McpRig::FKeptFile& File, const TArray<uint8>& Bytes, const FMcpProjectFileStamp& Expected)
		{
			const bool bWritten = McpReplaceProjectFile(File.Path, Bytes, Expected, Stamp, Why);
			File.Written = McpRig::FileStateWritten(Stamp);
			return bWritten && Record.Note(File, false, Why);
		};
		TestTrue(TEXT("over"), WriteNoted(Over, Ours, Over.Kept.Stamp));
		TestTrue(TEXT("made"), WriteNoted(Made, Ours, FMcpProjectFileStamp()));
		TestTrue(TEXT("written once"), WriteNoted(First, Ours, First.Kept.Stamp));
		TestTrue(TEXT("written again"), WriteNoted(Second, Again, First.Written.Stamp));
		TestTrue(TEXT("written, then changed by another writer"), WriteNoted(Changed, Ours, Changed.Kept.Stamp) && McpWriteProjectFile(Changed.Path, Theirs, Why));
		// Under way: the file reached the name before the editor stopped; a write that changed nothing; and one before
		// which another program put a file of the same bytes there.
		for (McpRig::FKeptFile* File : {&Pending, &Untouched, &Alike})
		{
			File->BeforeSave = File->Kept;
			TestTrue(TEXT("under way"), Record.Note(*File, true, Why));
		}
		TestTrue(TEXT("its file reached the name"), McpReplaceProjectFile(Pending.Path, Ours, Pending.Kept.Stamp, Stamp, Why, nullptr,
			[&](const FMcpProjectFileStamp& New) { return Record.Note(Pending, true, Why, New); }));
#if !PLATFORM_WINDOWS
		TestFalse(TEXT("a write its caller refuses once told of its file"), McpReplaceProjectFile(Alike.Path, Ours, Alike.Kept.Stamp, Stamp, Why, nullptr,
			[&](const FMcpProjectFileStamp& New) { return Record.Note(Alike, true, Why, New) && false; }));
		TestTrue(TEXT("changes nothing"), Why.Contains(TEXT("could not record")) && McpRig::FileStateAt(Alike.Path).Stamp.Same(Alike.Kept.Stamp));
		FPlatformProcess::Sleep(0.05f); // the next file's write time is its own, whatever the file system's step
#endif
		TestTrue(TEXT("another program's file of the same bytes"), McpWriteProjectFile(Alike.Path, Ours, Why));
		Running = RecordsFolder() / NewFolders[0];
#if !PLATFORM_WINDOWS
		struct stat Private;
		TestTrue(TEXT("only this user may enter the record's folder"), stat(TCHAR_TO_UTF8(*Running), &Private) == 0 && (Private.st_mode & 07777) == 0700);
#endif
		// Another editor (or a commandlet) starting on the project now: the compile still runs, so nothing is put back.
		TestEqual(TEXT("a compile under way is not put back"), McpRig::PutBackUnfinishedCompiles(), 0);
		TArray<uint8> There;
		for (const McpRig::FKeptFile* File : {&Over, &Made, &Pending})
			TestTrue(TEXT("what it wrote stays"), FFileHelper::LoadFileToArray(There, *File->Path) && There == Ours);
		TestTrue(TEXT("and so does its record"), FPaths::FileExists(Running / TEXT("record.json")));
		Copy = StopNow(NewFolders[0]);
	}
	TestFalse(TEXT("a compile that finished leaves nothing of its record"), IFileManager::Get().DirectoryExists(*Running));
	TestTrue(TEXT("a folder where the note goes"), IFileManager::Get().MakeDirectory(*(Copy / TEXT("left.txt")), false));
	TestEqual(TEXT("the editor's next start finds one compile to put back"), McpRig::PutBackUnfinishedCompiles(), 1);
	TestTrue(TEXT("whose record stays while the note cannot be written"), FPaths::FileExists(Copy / TEXT("record.json")));
	TestTrue(TEXT("the note's name free again"), IFileManager::Get().DeleteDirectory(*(Copy / TEXT("left.txt")), true, false));
	TestEqual(TEXT("the start after that finds it again"), McpRig::PutBackUnfinishedCompiles(), 1);
	TArray<uint8> Read;
	const auto Holds = [&](const TCHAR* Name, const TArray<uint8>& Bytes) { return FFileHelper::LoadFileToArray(Read, *(Dir / Name)) && Read == Bytes; };
	TestTrue(TEXT("a file written over is back as kept"), Holds(Names[0], Kept));
	TestFalse(TEXT("a file made is removed"), FPaths::FileExists(Dir / Names[1]));
	TestTrue(TEXT("a write under way whose file reached the name is put back"), Holds(Names[2], PLATFORM_WINDOWS ? Ours : Kept));
	TestTrue(TEXT("another program's file of the same bytes stays"), Holds(Names[6], Ours));
	TestTrue(TEXT("one that changed nothing needs nothing"), Holds(Names[3], Kept));
	TestTrue(TEXT("another writer's file stays"), Holds(Names[4], Theirs));
	TestTrue(TEXT("a file written twice is back as kept"), Holds(Names[5], Kept));
	FString Note;
	TestFalse(TEXT("the record is not acted on again"), FPaths::FileExists(Copy / TEXT("record.json")));
	TestTrue(TEXT("the file left is named, with whose each kept copy is"), FFileHelper::LoadFileToString(Note, *(Copy / TEXT("left.txt"))) &&
		Note.Contains(Dir / Names[4]) && Note.Contains(TEXT("not the one expected")) && Note.Contains(TEXT("kept-4 -> ")) &&
		Note.Contains(Dir / Names[6]) && Note.Contains(TEXT("not known to be this compile's")));
	TestTrue(TEXT("its kept bytes stay"), FFileHelper::LoadFileToArray(Read, *(Copy / TEXT("kept-4"))) && Read == Kept);
	TestEqual(TEXT("nothing else is left to put back"), McpRig::PutBackUnfinishedCompiles(), 0);
	IFileManager::Get().DeleteDirectory(*Copy, false, true);
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	return true;
}
#endif
