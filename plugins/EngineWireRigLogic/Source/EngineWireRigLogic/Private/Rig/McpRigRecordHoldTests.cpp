// Copyright (c) 2025 EngineWire Contributors
#include "Rig/McpRig.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_RIGLOGIC
#include "Async/ParallelFor.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Rig/McpRigCompileRecord.h"
#include <atomic>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRigRecordHoldTest, "EngineWire.Character.RigRecordHold", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A record is held by one editor at a time, however fast several take it and let it go, and one whose hold cannot be made
// is refused.
bool FMcpRigRecordHoldTest::RunTest(const FString&)
{
	FString Why;
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Tests/RigHold"));
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	McpRig::FRecordHold First, Second;
	TestTrue(TEXT("a record held"), McpMakeOwnProjectFolder(Folder, Why) && First.Take(Folder, Why) == McpRig::ERecordHold::Held);
	TestTrue(TEXT("is refused to another"), Second.Take(Folder, Why) == McpRig::ERecordHold::Refused);
	First.LetGo();
	TestTrue(TEXT("until it is let go"), Second.Take(Folder, Why) == McpRig::ERecordHold::Held);
	Second.LetGo();
	TestTrue(TEXT("a folder at its file's name"), IFileManager::Get().MakeDirectory(*(Folder / TEXT("held")), false));
	TestTrue(TEXT("refuses it, saying so"), First.Take(Folder, Why) == McpRig::ERecordHold::Refused && Why.Contains(TEXT("could not be made and locked")));
	TestTrue(TEXT("until that folder is gone"), IFileManager::Get().DeleteDirectory(*(Folder / TEXT("held")), true, false));
	// Four that take it and let go as fast as they can, each until it had it 200 times (how many tries that costs depends
	// on how long a holder is off the processor): the file one holds is never another's removed one.
	const double Deadline = FPlatformTime::Seconds() + 60.0;
	std::atomic<int32> Holders{0}, Taken{0}, Shared{0};
	ParallelFor(4, [&](int32)
	{
		FString Unheld;
		for (int32 Mine = 0; Mine < 200 && FPlatformTime::Seconds() < Deadline; FPlatformProcess::Sleep(0.f))
		{
			McpRig::FRecordHold Hold;
			if (Hold.Take(Folder, Unheld) != McpRig::ERecordHold::Held) continue;
			++Mine;
			++Taken;
			if (++Holders > 1) ++Shared;
			FPlatformProcess::Sleep(0.f);
			--Holders;
			Hold.LetGo();
		}
	});
	TestEqual(TEXT("taken as often as each wanted it"), Taken.load(), 800);
	TestEqual(TEXT("never by two at once"), Shared.load(), 0);
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}
#endif
