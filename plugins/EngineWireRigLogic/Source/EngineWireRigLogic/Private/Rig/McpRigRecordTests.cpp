// Copyright (c) 2025 EngineWire Contributors
#include "Rig/McpRig.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_RIGLOGIC
#include "Async/ParallelFor.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Rig/McpRigCompileRecord.h"
#include <atomic>
#if !PLATFORM_WINDOWS
#include <sys/stat.h>
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRigCompileRecordTest, "EngineWire.Character.RigCompileRecord", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpRigRecordTest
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

const TCHAR* const RecordName = TEXT("record.json");
const TArray<uint8> KeptBytes = {1, 2, 3, 4}, Ours = {5, 6, 7}, Again = {8, 9}, Theirs = {10, 11, 12, 13, 14};

bool Holds(const FString& Path, const TArray<uint8>& Bytes)
{
	TArray<uint8> Read;
	return FFileHelper::LoadFileToArray(Read, *Path, FILEREAD_Silent) && Read == Bytes;
}

// The editor stopping now: the record as it stands copied to a folder of this user's own, which the record's own removal
// on the way out leaves.
FString StopNow(const FString& Running)
{
	const FString Copy = RecordsFolder() / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	TArray<FString> Files;
	FString Why;
	McpMakeOwnProjectFolder(Copy, Why);
	IFileManager::Get().FindFiles(Files, *(Running / TEXT("*")), true, false);
	for (const FString& File : Files) IFileManager::Get().Copy(*(Copy / File), *(Running / File));
	return Copy;
}

// One compile's outputs under Dir and its record: the first it makes, the others are there before it with the kept bytes
// (a name given twice is one file written twice, as a package the mesh's save writes again is).
struct FCompile
{
	FString Dir, Running, Why;
	TArray<TUniquePtr<McpRig::FKeptFile>> Files;
	McpRig::FCompileRecord Record;
	FMcpProjectFileStamp Stamp;

	bool Begin(FAutomationTestBase& Test, const FString& InDir, const TArray<FString>& Names)
	{
		Dir = InDir;
		IFileManager::Get().DeleteDirectory(*Dir, false, true);
		TArray<const McpRig::FKeptFile*> All;
		bool bBegun = true;
		for (int32 Index = 0; Index < Names.Num(); ++Index)
		{
			const FString Path = Dir / Names[Index];
			if (Index > 0 && !FPaths::FileExists(Path)) bBegun = McpWriteProjectFile(Path, KeptBytes, Why) && bBegun;
			bBegun = McpRig::KeepFile(Path, *Files.Add_GetRef(MakeUnique<McpRig::FKeptFile>()), Why) && bBegun;
			All.Add(Files.Last().Get());
		}
		const TSet<FString> Before = RecordFolders();
		bBegun = bBegun && Record.Begin(All, Why);
		const TArray<FString> Made = RecordFolders().Difference(Before).Array();
		bBegun = bBegun && Made.Num() == 1;
		Running = bBegun ? RecordsFolder() / Made[0] : FString();
		return Test.TestTrue(TEXT("a compile begun and recorded: ") + Why, bBegun);
	}
	// Written over the file kept (or the one given) and noted.
	bool Write(int32 Index, const TArray<uint8>& Bytes, const FMcpProjectFileStamp* Over = nullptr)
	{
		McpRig::FKeptFile& File = *Files[Index];
		const bool bWritten = McpReplaceProjectFile(File.Path, Bytes, Over ? *Over : File.Kept.Stamp, Stamp, Why);
		File.Written = McpRig::FileStateWritten(Stamp);
		return bWritten && Record.Note(File, false, Why);
	}
	bool UnderWay(int32 Index)
	{
		Files[Index]->BeforeSave = Files[Index]->Kept;
		return Record.Note(*Files[Index], true, Why);
	}
};
} // namespace McpRigRecordTest

// A compile the editor stopped between its writes is put back at the next start whole or not at all. Whole: a file it
// wrote over goes back to its kept bytes, a file it made is removed, a write under way whose file reached the name is put
// back, one that changed nothing needs nothing, and a file written twice goes back to as kept. Not at all, where another
// writer changed one of its files, put one of the very bytes it was to write there while that write was under way, or the
// file it saved could not be shown to be its own, or where one of its files is read-only now, or in a folder that is not
// there now: every output stays as it is, named, with the kept bytes beside the
// record and a note of whose they are; the record stays while that note cannot be written. A compile that failed and could
// not put a file back leaves such a note too, also where it had no file to keep. The kept bytes are this user's
// alone, and a record where others may write is not acted on. While the compile still runs, another editor's start leaves
// it alone: a record is held by one editor at a time, and one whose hold cannot be made is refused.
bool FMcpRigCompileRecordTest::RunTest(const FString&)
{
	using namespace McpRigRecordTest;
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Tests/RigRecord"));
	McpRig::PutBackUnfinishedCompiles(); // what an earlier editor left, so only this test's records are found below
	FString Why, Note;
	{
		const FString Dir = Root / TEXT("Whole"), Made = Dir / TEXT("Made.dna"), Over = Dir / TEXT("Over.dna"), Twice = Dir / TEXT("Twice.uasset");
		const FString Untouched = Dir / TEXT("Untouched.dna"), Pending = Dir / TEXT("Pending.dna");
		FString Copy, Running;
		{
			FCompile Compile;
			if (!Compile.Begin(*this, Dir, {TEXT("Made.dna"), TEXT("Over.dna"), TEXT("Twice.uasset"), TEXT("Twice.uasset"), TEXT("Untouched.dna"), TEXT("Pending.dna")})) return false;
			TestTrue(TEXT("a file made, one written over"), Compile.Write(0, Ours) && Compile.Write(1, Ours));
			TestTrue(TEXT("one written twice"), Compile.Write(2, Ours) && Compile.Write(3, Again, &Compile.Files[2]->Written.Stamp));
			TestTrue(TEXT("a write under way that changed nothing"), Compile.UnderWay(4));
#if !PLATFORM_WINDOWS
			// Which file a write is about to put at the name is told beforehand, but on Windows.
			McpRig::FKeptFile& File = *Compile.Files[5];
			TestTrue(TEXT("one under way"), Compile.UnderWay(5));
			TestFalse(TEXT("refused by its caller once told of its file"), McpReplaceProjectFile(Pending, Ours, File.Kept.Stamp, Compile.Stamp, Why, nullptr,
				[&](const FMcpProjectFileStamp& New) { return Compile.Record.Note(File, true, Why, New) && false; }));
			TestTrue(TEXT("changes nothing"), Why.Contains(TEXT("could not record")) && McpRig::FileStateAt(Pending).Stamp.Same(File.Kept.Stamp));
			TestTrue(TEXT("and one whose file reached the name"), McpReplaceProjectFile(Pending, Ours, File.Kept.Stamp, Compile.Stamp, Why, nullptr,
				[&](const FMcpProjectFileStamp& New) { return Compile.Record.Note(File, true, Why, New); }));
			struct stat Private;
			TestTrue(TEXT("only this user may enter the record's folder"), stat(TCHAR_TO_UTF8(*Compile.Running), &Private) == 0 && (Private.st_mode & 07777) == 0700);
#endif
			// Another editor (or a commandlet) starting on the project now: the compile still runs, so nothing is put back.
			TestEqual(TEXT("a compile under way is not put back"), McpRig::PutBackUnfinishedCompiles(), 0);
			TestTrue(TEXT("what it wrote and its record stay"), Holds(Made, Ours) && Holds(Over, Ours) && Holds(Twice, Again) && FPaths::FileExists(Compile.Running / RecordName));
			Running = Compile.Running;
			Copy = StopNow(Running);
		}
		TestFalse(TEXT("a compile that finished leaves nothing of its record"), IFileManager::Get().DirectoryExists(*Running));
#if !PLATFORM_WINDOWS
		TestTrue(TEXT("a record where others may write"), chmod(TCHAR_TO_UTF8(*Copy), 0770) == 0);
		TestEqual(TEXT("is not acted on"), McpRig::PutBackUnfinishedCompiles(), 0);
		TestTrue(TEXT("nothing changed"), Holds(Made, Ours) && Holds(Over, Ours) && FPaths::FileExists(Copy / RecordName) && chmod(TCHAR_TO_UTF8(*Copy), 0700) == 0);
#endif
		TestEqual(TEXT("the editor's next start puts it back"), McpRig::PutBackUnfinishedCompiles(), 1);
		TestFalse(TEXT("a file made is removed"), FPaths::FileExists(Made));
		TestTrue(TEXT("a file written over is back as kept"), Holds(Over, KeptBytes));
		TestTrue(TEXT("and one written twice"), Holds(Twice, KeptBytes));
		TestTrue(TEXT("a write under way is back or needs nothing"), Holds(Untouched, KeptBytes) && Holds(Pending, KeptBytes));
		TestFalse(TEXT("nothing of its record is left"), IFileManager::Get().DirectoryExists(*Copy));
	}
	// Left whole, by why: a file is not the one the compile left, or cannot be told, is read-only, or its folder is gone.
	const TCHAR* const Reasons[] = {TEXT("not the one this compile left"), TEXT("not known to be this compile's"), TEXT("not known to be this compile's"),
		TEXT("could not be opened for writing"), TEXT("its folder is not there")};
	IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
	for (int32 Case = 0; Case < 5; ++Case)
	{
		const FString Dir = Root / TEXT("Left"), New = Dir / TEXT("New"), Made = New / TEXT("Made.dna"), Over = Dir / TEXT("Over.dna"), Other = Dir / TEXT("Other.uasset");
		const TArray<uint8>& There = Case == 0 ? Theirs : Ours;
		FString Copy;
		{
			FCompile Compile;
			if (!Compile.Begin(*this, Dir, {TEXT("New/Made.dna"), TEXT("Over.dna"), TEXT("Other.uasset")})) return false;
			TestTrue(TEXT("a file made, one written over"), Compile.Write(0, Ours) && Compile.Write(1, Ours));
			McpRig::FKeptFile& File = *Compile.Files[2];
			if (Case == 0) TestTrue(TEXT("one another writer changed since"), Compile.Write(2, Ours));
			if (Case == 1) TestTrue(TEXT("one under way when another program put the same bytes there"), Compile.UnderWay(2));
			TestTrue(TEXT("the other file"), Case < 3 ? McpWriteProjectFile(Other, There, Why) : Compile.Write(2, Ours));
			if (Case == 2)
			{
				File.BeforeSave = File.Kept, File.bUnproved = true;
				TestTrue(TEXT("one saved that could not be shown to be its own"), Compile.Record.Note(File, false, Why));
			}
			Copy = StopNow(Compile.Running);
		}
		if (Case == 3) TestTrue(TEXT("one read-only since"), Disk.SetReadOnly(*Other, true));
		if (Case == 4) TestTrue(TEXT("one it made in a folder that is not there now"), Disk.MoveFile(*(Dir / TEXT("Away")), *New));
		TestTrue(TEXT("a folder where the note goes"), IFileManager::Get().MakeDirectory(*(Copy / TEXT("left.txt")), false));
		TestEqual(TEXT("the next start puts nothing back"), McpRig::PutBackUnfinishedCompiles(), 0);
		TestTrue(TEXT("whose record stays while the note cannot be written"), FPaths::FileExists(Copy / RecordName));
		TestTrue(TEXT("the note's name free again"), IFileManager::Get().DeleteDirectory(*(Copy / TEXT("left.txt")), true, false));
		TestEqual(TEXT("nor does the start after that"), McpRig::PutBackUnfinishedCompiles(), 0);
		if (Case == 3) Disk.SetReadOnly(*Other, false);
		if (Case == 4) TestTrue(TEXT("the folder back"), Disk.MoveFile(*New, *(Dir / TEXT("Away"))));
		TestTrue(TEXT("every output stays as it was"), Holds(Made, Ours) && Holds(Over, Ours) && Holds(Other, There));
		TestTrue(TEXT("each is named, with why and whose each kept copy is"), FFileHelper::LoadFileToString(Note, *(Copy / TEXT("left.txt"))) &&
			Note.Contains(Other) && Note.Contains(Reasons[Case]) && Note.Contains(Made) && Note.Contains(TEXT("to stay with the others")) &&
			Note.Contains(TEXT("kept-1 -> ")) && Note.Contains(TEXT("kept-2 -> ")));
		TestTrue(TEXT("the kept bytes stay"), Holds(Copy / TEXT("kept-1"), KeptBytes) && Holds(Copy / TEXT("kept-2"), KeptBytes));
		TestFalse(TEXT("the record is not acted on again"), FPaths::FileExists(Copy / RecordName));
		IFileManager::Get().DeleteDirectory(*Copy, false, true);
	}
	{
		// One that goes as the others are put back, after each was looked at (here a second name of one just put back): the
		// compile is not counted as put back, and that one is named.
		const FString Dir = Root / TEXT("Late"), Over = Dir / TEXT("Over.dna");
		FString Copy;
		{
			FCompile Compile;
			if (!Compile.Begin(*this, Dir, {TEXT("Made.dna"), TEXT("Over.dna"), TEXT("./Over.dna")})) return false;
			TestTrue(TEXT("one file under two names"), Compile.Write(1, Ours));
			Compile.Files[2]->Written = Compile.Files[1]->Written;
			TestTrue(TEXT("recorded as both"), Compile.Record.Note(*Compile.Files[2], false, Why));
			Copy = StopNow(Compile.Running);
		}
		TestEqual(TEXT("a compile not put back in full is not counted"), McpRig::PutBackUnfinishedCompiles(), 0);
		TestTrue(TEXT("what it could not put back is named"), Holds(Over, KeptBytes) && FFileHelper::LoadFileToString(Note, *(Copy / TEXT("left.txt"))) &&
			Note.Contains(TEXT("not the one expected")) && !Note.Contains(TEXT("to stay with the others")) && !FPaths::FileExists(Copy / RecordName));
		IFileManager::Get().DeleteDirectory(*Copy, false, true);
	}
	// A failed compile that could not put a file back leaves a note of it, where none of its files was there before too;
	// one that failed before it was recorded has no folder to tell.
	TestEqual(TEXT("no compile begun, no folder"), McpRig::FCompileRecord().Keep({TEXT("a mesh")}), FString());
	for (const int32 Outputs : {1, 2})
	{
		const FString Dir = Root / TEXT("Failed"), Made = Dir / TEXT("Made.dna");
		TArray<FString> Names = {TEXT("Made.dna"), TEXT("Over.dna")};
		Names.SetNum(Outputs);
		FString Kept, Running;
		{
			FCompile Compile;
			if (!Compile.Begin(*this, Dir, Names)) return false;
			TestTrue(TEXT("a file made"), Compile.Write(0, Ours));
			Running = Compile.Running;
			Kept = Compile.Record.Keep({Made + TEXT(" (it could not be removed)")});
		}
		TestEqual(TEXT("its folder is told, from the project's"), Kept, TEXT("Saved/EngineWire/RigCompiles") / FPaths::GetCleanFilename(Running));
		TestTrue(TEXT("the file is named in a note there"), FFileHelper::LoadFileToString(Note, *(Running / TEXT("left.txt"))) && Note.Contains(Made) &&
			Note.Contains(Outputs == 1 ? TEXT("none is kept here") : TEXT("kept-1 -> ")) && FPaths::FileExists(Running / TEXT("kept-1")) == (Outputs == 2));
		TestTrue(TEXT("no record is left, so a start leaves the file and the note"), !FPaths::FileExists(Running / RecordName) && McpRig::PutBackUnfinishedCompiles() == 0 && Holds(Made, Ours) && FPaths::FileExists(Running / TEXT("left.txt")));
		IFileManager::Get().DeleteDirectory(*Running, false, true);
		if (Outputs == 1) continue;
		// Where that note cannot be written no folder is told: its record and the kept file stay, for the next start.
		{
			FCompile Compile;
			if (!Compile.Begin(*this, Dir, Names)) return false;
			Running = Compile.Running;
			TestTrue(TEXT("a file made, a folder where the note goes"), Compile.Write(0, Ours) && IFileManager::Get().MakeDirectory(*(Running / TEXT("left.txt")), false));
			TestEqual(TEXT("no note, no folder told"), Compile.Record.Keep({Made}), FString());
		}
		TestTrue(TEXT("its record and the kept file stay"), FPaths::FileExists(Running / RecordName) && Holds(Running / TEXT("kept-1"), KeptBytes) && Holds(Made, Ours));
		TestTrue(TEXT("and the next start puts it back"), McpRig::PutBackUnfinishedCompiles() == 1 && !FPaths::FileExists(Made) && !FPaths::DirectoryExists(Running));
	}
	{
		const FString Folder = Root / TEXT("Hold");
		McpRig::FRecordHold First, Second;
		TestTrue(TEXT("a record held"), McpMakeOwnProjectFolder(Folder, Why) && First.Take(Folder, Why) == McpRig::ERecordHold::Held);
		TestTrue(TEXT("is refused to another"), Second.Take(Folder, Why) == McpRig::ERecordHold::Refused);
		First.LetGo();
		TestTrue(TEXT("until it is let go"), Second.Take(Folder, Why) == McpRig::ERecordHold::Held);
		Second.LetGo();
		TestTrue(TEXT("a folder at its file's name"), IFileManager::Get().MakeDirectory(*(Folder / TEXT("held")), false));
		TestTrue(TEXT("refuses it, saying so"), First.Take(Folder, Why) == McpRig::ERecordHold::Refused && Why.Contains(TEXT("could not be made and locked")));
		IFileManager::Get().DeleteDirectory(*(Folder / TEXT("held")), true, false);
		// Four that take it and let go as fast as they can: the file one holds is never another's removed one.
		std::atomic<int32> Holders{0}, Taken{0}, Shared{0};
		ParallelFor(4, [&](int32)
		{
			FString Unheld;
			for (int32 Try = 0; Try < 2000; ++Try)
			{
				McpRig::FRecordHold Hold;
				if (Hold.Take(Folder, Unheld) != McpRig::ERecordHold::Held) continue;
				++Taken;
				if (++Holders > 1) ++Shared;
				FPlatformProcess::Sleep(0.f);
				--Holders;
				Hold.LetGo();
			}
		});
		TestTrue(TEXT("taken many times over"), Taken.load() > 100);
		TestEqual(TEXT("never by two at once"), Shared.load(), 0);
	}
	IFileManager::Get().DeleteDirectory(*Root, false, true);
	return true;
}
#endif
