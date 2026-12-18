// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#if WITH_DEV_AUTOMATION_TESTS && !PLATFORM_WINDOWS
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Tests/ProjectFile/McpProjectFileTestSupport.h"
#include <errno.h>
#include <sys/stat.h>
#if PLATFORM_LINUX
#include <sys/xattr.h>
#endif

using namespace McpProjectFileTest;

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
	// The mode of the file there changes as its access is copied (after the new bytes got its owner and list, before
	// their mode): the copy would pair two states, so the replace is refused and the file goes back with the mode it has
	// now, nothing left beside it; the new bytes, which got a wider mode than they keep, wait in a folder no other user
	// can enter.
	bool bShut = false;
	auto AtAccess = [&Folder, &bShut](TFunction<void(const FString&)> Change)
	{
		McpProjectFileOpen::BetweenSteps = [&Folder, &bShut, Change](const TCHAR* Step, const FString& Made)
		{
			const TArray<FString> Aside = Beside(Folder, TEXT("kept.dna"), TEXT("mcp-aside"));
			if (FCString::Strcmp(Step, TEXT("access")) != 0 || Aside.Num() != 1) return;
			bShut = StagedShut(Folder, Made);
			Change(Folder / Aside[0]);
		};
	};
	TestTrue(TEXT("set up"), McpWriteProjectFile(File, Theirs, Why) && chmod(TCHAR_TO_UTF8(*File), 0600) == 0 && McpReadProjectFile(File, Read, Kept, Why));
	AtAccess([](const FString& Aside) { chmod(TCHAR_TO_UTF8(*Aside), 0644); });
	const bool bMode = McpReplaceProjectFile(File, Ours, Kept, Put, Why);
	McpProjectFileOpen::BetweenSteps = nullptr;
	TestTrue(FString::Printf(TEXT("replace: refused when the mode of the file there changes as it is copied (%s)"), *Why), !bMode && Load(File) == Theirs && stat(TCHAR_TO_UTF8(*File), &Stat) == 0 && (Stat.st_mode & 07777) == 0644 && Beside(Folder, TEXT("kept.dna"), TEXT("mcp-")).Num() == 0);
	TestTrue(TEXT("replace: the new bytes wait in a folder no other user can enter"), bShut);
#if PLATFORM_LINUX
	// An access list naming one more user, its group entry tighter than its mask (version 2; owner rw, user 1234 r, group
	// none, mask r, others none).
	TArray<uint8> Acl, After;
	auto Add = [&Acl](uint32 Value, int32 Size) { for (int32 Byte = 0; Byte < Size; ++Byte) Acl.Add(uint8(Value >> (8 * Byte))); };
	Add(2, 4);
	const uint32 Entries[5][3] = {{1, 6, ~0u}, {2, 4, 1234}, {4, 0, ~0u}, {16, 4, ~0u}, {32, 0, ~0u}};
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
		// The list goes on the new bytes before their mode does: the mode alone would open the group's class to the mask.
		TArray<uint8> Midway;
		McpProjectFileOpen::BetweenSteps = [&Midway, &Acl, &Folder](const TCHAR* Step, const FString& Made)
		{
			if (FCString::Strcmp(Step, TEXT("access")) != 0) return;
			Midway.SetNumZeroed(Acl.Num() + 64);
			Midway.SetNum(FMath::Max(0, int32(getxattr(TCHAR_TO_UTF8(*(Folder / Made)), "system.posix_acl_access", Midway.GetData(), Midway.Num()))));
		};
		const bool bPut = McpReplaceProjectFile(File, Ours, Kept, Put, Why);
		McpProjectFileOpen::BetweenSteps = nullptr;
		TestTrue(TEXT("before their mode the new bytes hold the whole list, the group's entry as tight as it was"), Midway == Acl);
		After.SetNumZeroed(Acl.Num() + 64);
		const ssize_t Got = bPut ? getxattr(TCHAR_TO_UTF8(*File), "system.posix_acl_access", After.GetData(), After.Num()) : -1;
		After.SetNum(FMath::Max(0, int32(Got)));
		TestTrue(TEXT("the access list is kept by the new bytes"), bPut && Load(File) == Ours && After == Acl);
		// The list of the file there changes as it is copied (user 1234 may write too): the copy would pair two states, so
		// the replace is refused and the file goes back with the list it has now.
		TArray<uint8> Wider = Acl;
		Wider[4 + 8 + 2] = 6;
		TestTrue(TEXT("set up"), McpWriteProjectFile(File, Theirs, Why) && setxattr(TCHAR_TO_UTF8(*File), "system.posix_acl_access", Acl.GetData(), Acl.Num(), 0) == 0 && McpReadProjectFile(File, Read, Kept, Why));
		AtAccess([&Wider](const FString& Aside) { setxattr(TCHAR_TO_UTF8(*Aside), "system.posix_acl_access", Wider.GetData(), Wider.Num(), 0); });
		const bool bWider = McpReplaceProjectFile(File, Ours, Kept, Put, Why);
		McpProjectFileOpen::BetweenSteps = nullptr;
		After.SetNumZeroed(Acl.Num() + 64);
		After.SetNum(FMath::Max(0, int32(getxattr(TCHAR_TO_UTF8(*File), "system.posix_acl_access", After.GetData(), After.Num()))));
		TestTrue(FString::Printf(TEXT("replace: refused when the list of the file there changes as it is copied (%s)"), *Why), !bWider && Load(File) == Theirs && After == Wider);
		// The list of the file there changes, or its mode does (which changes the list's mask), after its mode was read and
		// before its list is read again ("sampled"): those reads are no one state of it, so nothing is given to the new
		// bytes (closed to other users, and so they stay until they go) and the replace is refused, the file put back.
		for (const bool bList : {true, false})
		{
			TestTrue(TEXT("set up"), McpWriteProjectFile(File, Theirs, Why) && setxattr(TCHAR_TO_UTF8(*File), "system.posix_acl_access", Acl.GetData(), Acl.Num(), 0) == 0 && McpReadProjectFile(File, Read, Kept, Why));
			bool bChanged = false, bClosed = false, bGiven = false;
			McpProjectFileOpen::BetweenSteps = [&](const TCHAR* Step, const FString& Made)
			{
				const TArray<FString> Aside = Beside(Folder, TEXT("kept.dna"), TEXT("mcp-aside"));
				bGiven = bGiven || FCString::Strcmp(Step, TEXT("access")) == 0;
				if (bChanged || FCString::Strcmp(Step, TEXT("sampled")) != 0 || Aside.Num() != 1) return;
				const FTCHARToUTF8 At(*(Folder / Aside[0])), New(*(Folder / Made));
				bChanged = bList ? setxattr(At.Get(), "system.posix_acl_access", Wider.GetData(), Wider.Num(), 0) == 0 : chmod(At.Get(), 0600) == 0;
				bClosed = stat(New.Get(), &Stat) == 0 && (Stat.st_mode & 077) == 0 && getxattr(New.Get(), "system.posix_acl_access", nullptr, 0) < 0;
			};
			const bool bMixed = McpReplaceProjectFile(File, Ours, Kept, Put, Why);
			McpProjectFileOpen::BetweenSteps = nullptr;
			TestTrue(FString::Printf(TEXT("replace: refused, nothing given to the new bytes, when the %s of the file there changes between its reads (%s)"), bList ? TEXT("list") : TEXT("mode"), *Why),
				bChanged && bClosed && !bGiven && !bMixed && Load(File) == Theirs && Beside(Folder, TEXT("kept.dna"), TEXT("mcp-")).Num() == 0);
		}
		// A file with no list of its own, in a folder whose default list names user 1234: the new bytes take none from it,
		// nor does the folder they wait in.
		const FString Plain = Folder / TEXT("plain.dna");
		bShut = false;
		McpProjectFileOpen::BetweenSteps = [&](const TCHAR* Step, const FString& Made) { if (FCString::Strcmp(Step, TEXT("access")) == 0) bShut = StagedShut(Folder, Made); };
		const bool bDefault = setxattr(TCHAR_TO_UTF8(*Folder), "system.posix_acl_default", Acl.GetData(), Acl.Num(), 0) == 0 && McpWriteProjectFile(Plain, Theirs, Why);
		TestTrue(TEXT("set up"), bDefault && removexattr(TCHAR_TO_UTF8(*Plain), "system.posix_acl_access") == 0 && chmod(TCHAR_TO_UTF8(*Plain), 0640) == 0 && McpReadProjectFile(Plain, Read, Kept, Why));
		const bool bPlain = McpReplaceProjectFile(Plain, Ours, Kept, Put, Why) && Load(Plain) == Ours && stat(TCHAR_TO_UTF8(*Plain), &Stat) == 0 && (Stat.st_mode & 07777) == 0640;
		McpProjectFileOpen::BetweenSteps = nullptr;
		TestTrue(FString::Printf(TEXT("no access list is passed down to the new bytes or the folder they wait in (%s)"), *Why), bShut && bPlain && getxattr(TCHAR_TO_UTF8(*Plain), "system.posix_acl_access", nullptr, 0) < 0 && errno == ENODATA);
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
	const FString Next = NextBeside(TEXT("kept.dna"), TEXT("mcp-new"));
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
