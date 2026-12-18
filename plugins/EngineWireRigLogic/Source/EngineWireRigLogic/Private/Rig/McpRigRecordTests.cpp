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
// over goes back to its kept bytes, a file it made is removed, a write under way whose bytes reached the name is put
// back and one that changed nothing needs nothing, a file written twice goes back to as kept, and a file another writer
// changed since stays, named, its kept bytes beside the record with a note of whose they are.
bool FMcpRigCompileRecordTest::RunTest(const FString&)
{
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Tests/RigRecord"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	McpRig::PutBackUnfinishedCompiles(); // what an earlier editor left, so only this test's record is found below
	const TArray<uint8> Kept = {1, 2, 3, 4}, Ours = {5, 6, 7}, Again = {8, 9}, Theirs = {10, 11, 12, 13, 14};
	const TCHAR* const Names[] = {TEXT("Over.dna"), TEXT("Made.dna"), TEXT("Pending.dna"), TEXT("Untouched.dna"), TEXT("Theirs.dna"), TEXT("Twice.uasset")};
	FString Why;
	for (const TCHAR* Name : Names)
		if (FCString::Strcmp(Name, TEXT("Made.dna")) != 0) TestTrue(FString::Printf(TEXT("%s there"), Name), McpWriteProjectFile(Dir / Name, Kept, Why));
	McpRig::FKeptFile Over, Made, Pending, Untouched, Changed, First, Second;
	McpRig::FKeptFile* const Files[] = {&Over, &Made, &Pending, &Untouched, &Changed, &First, &Second};
	const TCHAR* const PathOf[] = {Names[0], Names[1], Names[2], Names[3], Names[4], Names[5], Names[5]};
	for (int32 Index = 0; Index < 7; ++Index) TestTrue(TEXT("kept"), McpRig::KeepFile(Dir / PathOf[Index], *Files[Index], Why));
	const TSet<FString> Before = RecordFolders();
	FString Copy;
	{
		McpRig::FCompileRecord Record;
		TestTrue(TEXT("recorded"), Record.Begin({&Over, &Made, &Pending, &Untouched, &Changed, &First, &Second}, Why));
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
		// Under way: the bytes reached the name before the editor stopped, and a write that changed nothing.
		FSHAHash Hash;
		FSHA1::HashBuffer(Ours.GetData(), uint64(Ours.Num()), Hash.Hash);
		Pending.BeforeSave = Pending.Kept;
		Untouched.BeforeSave = Untouched.Kept;
		TestTrue(TEXT("under way"), Record.Note(Pending, true, Why, &Hash) && Record.Note(Untouched, true, Why, &Hash));
		TestTrue(TEXT("its bytes reached the name"), McpReplaceProjectFile(Pending.Path, Ours, Pending.Kept.Stamp, Stamp, Why));
		Copy = StopNow(NewFolders[0]);
	}
	TestEqual(TEXT("the editor's next start finds one compile to put back"), McpRig::PutBackUnfinishedCompiles(), 1);
	TArray<uint8> Read;
	const auto Holds = [&](const TCHAR* Name, const TArray<uint8>& Bytes) { return FFileHelper::LoadFileToArray(Read, *(Dir / Name)) && Read == Bytes; };
	TestTrue(TEXT("a file written over is back as kept"), Holds(Names[0], Kept));
	TestFalse(TEXT("a file made is removed"), FPaths::FileExists(Dir / Names[1]));
	TestTrue(TEXT("a write under way that reached the name is put back"), Holds(Names[2], Kept));
	TestTrue(TEXT("one that changed nothing needs nothing"), Holds(Names[3], Kept));
	TestTrue(TEXT("another writer's file stays"), Holds(Names[4], Theirs));
	TestTrue(TEXT("a file written twice is back as kept"), Holds(Names[5], Kept));
	FString Note;
	TestFalse(TEXT("the record is not acted on again"), FPaths::FileExists(Copy / TEXT("record.json")));
	TestTrue(TEXT("the file left is named, with whose each kept copy is"), FFileHelper::LoadFileToString(Note, *(Copy / TEXT("left.txt"))) &&
		Note.Contains(Dir / Names[4]) && Note.Contains(TEXT("not the one expected")) && Note.Contains(TEXT("kept-4 -> ")));
	TestTrue(TEXT("its kept bytes stay"), FFileHelper::LoadFileToArray(Read, *(Copy / TEXT("kept-4"))) && Read == Kept);
	TestEqual(TEXT("nothing else is left to put back"), McpRig::PutBackUnfinishedCompiles(), 0);
	IFileManager::Get().DeleteDirectory(*Copy, false, true);
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	return true;
}
#endif
