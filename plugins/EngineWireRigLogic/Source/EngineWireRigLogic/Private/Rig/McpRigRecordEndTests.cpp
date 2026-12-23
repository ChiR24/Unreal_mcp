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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRigRecordEndTest, "EngineWire.Character.RigRecordEnd", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A compile that finished is never put back: where a file of its record could not be removed as it ended, the record is
// said to have ended, the next start leaves its outputs and removes the rest of it (but files kept for recovery by hand,
// with their note). One whose record can be neither removed nor said to have ended is told, and stays held as it stands.
bool FMcpRigRecordEndTest::RunTest(const FString&)
{
	const FString Records = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/RigCompiles"));
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Tests/RigRecordEnd")), Made = Dir / TEXT("Made.dna");
	const auto Folders = [&Records]() { TArray<FString> Names; IFileManager::Get().FindFiles(Names, *(Records / TEXT("*")), false, true); return TSet<FString>(Names); };
	const auto There = [](const FString& File) { return FPaths::FileExists(File); };
	McpRig::PutBackUnfinishedCompiles(); // what an earlier editor left, so only this test's records are found below
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	// A compile that made one file, its record's text kept to stand for one that could not be removed.
	FString Why, Text;
	McpRig::FKeptFile File;
	McpRig::FCompileRecord Record;
	const TSet<FString> Before = Folders();
	const bool bBegun = McpRig::KeepFile(Made, File, Why) && Record.Begin({&File}, Why);
	const TArray<FString> New = Folders().Difference(Before).Array();
	FMcpProjectFileStamp Stamp;
	const bool bWritten = bBegun && New.Num() == 1 && McpReplaceProjectFile(Made, {1, 2, 3}, File.Kept.Stamp, Stamp, Why);
	File.Written = McpRig::FileStateWritten(Stamp);
	if (!TestTrue(TEXT("a compile recorded, its file written: ") + Why, bWritten && Record.Note(File, false, Why))) return false;
	const FString Running = Records / New[0];
	TestTrue(TEXT("its record"), FFileHelper::LoadFileToString(Text, *(Running / TEXT("record.json"))));
	const auto Standing = [&](std::initializer_list<const TCHAR*> Beside)
	{
		const FString Folder = Records / FGuid::NewGuid().ToString(EGuidFormats::Digits);
		McpMakeOwnProjectFolder(Folder, Why);
		FFileHelper::SaveStringToFile(Text, *(Folder / TEXT("record.json")));
		for (const TCHAR* const Name : Beside) FFileHelper::SaveStringToFile(TEXT("a test's"), *(Folder / Name));
		return Folder;
	};
#if !PLATFORM_WINDOWS
	// Nothing can be removed from, or made in, a folder closed to writing.
	chmod(TCHAR_TO_UTF8(*Running), 0500);
	TestTrue(TEXT("a record that stands is told"), !Record.End(Why) && !Why.IsEmpty() && There(Running / TEXT("record.json")));
	chmod(TCHAR_TO_UTF8(*Running), 0700);
	TestEqual(TEXT("and is held still, so no start acts on it"), McpRig::PutBackUnfinishedCompiles(), 0);
	TestTrue(TEXT("its file there"), There(Made));
#endif
	TestTrue(TEXT("ended, with nothing left of it"), Record.End(Why) && !FPaths::DirectoryExists(Running) && Record.End(Why));
	const FString Ended = Standing({TEXT("record-ended.txt"), TEXT("kept-0")}), Noted = Standing({TEXT("record-ended.txt"), TEXT("kept-0"), TEXT("left.txt")});
	TestEqual(TEXT("one that ended is not put back"), McpRig::PutBackUnfinishedCompiles(), 0);
	TestTrue(TEXT("its file stays"), There(Made));
	TestFalse(TEXT("its record goes"), FPaths::DirectoryExists(Ended));
	TestTrue(TEXT("but what is kept for recovery by hand"), There(Noted / TEXT("kept-0")) && There(Noted / TEXT("left.txt")) && !There(Noted / TEXT("record.json")) && !There(Noted / TEXT("record-ended.txt")));
	IFileManager::Get().DeleteDirectory(*Noted, false, true);
	Standing({});
	TestTrue(TEXT("the same record not said to have ended is put back"), McpRig::PutBackUnfinishedCompiles() == 1 && !There(Made));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	return true;
}
#endif
