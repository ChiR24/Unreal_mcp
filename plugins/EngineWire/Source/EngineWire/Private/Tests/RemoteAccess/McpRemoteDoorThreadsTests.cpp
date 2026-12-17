#include "MCP/RemoteAccess/McpRemoteConfig.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/QueuedThreadPool.h"
#include "Tests/AutomationCommon.h"
#include "Tests/RemoteAccess/McpRemoteDoorTesting.h"

#include <atomic>

// Connections from the internet run on the MCP server's own threads, as local ones do. A visitor who holds the remote
// door's connections open without sending a request keeps none of the engine's shared workers (GThreadPool) busy, and
// the door still answers a real request meanwhile.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteDoorThreadsTest, "EngineWire.RemoteAccess.Door.OwnThreads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// One fewer than the remote apps' 16 connections, so one is left for the request asked meanwhile.
constexpr int32 HeldConnections = 15;
}

bool FMcpRemoteDoorThreadsTest::RunTest(const FString& Parameters)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bEnabled || !McpRemoteDoorTest::Answers(Config.Port, Config.Authority))
	{
		AddInfo(TEXT("Remote access is not on here, or its door does not answer (another program may hold its port)."));
		return true;
	}
	// Held as a slow visitor holds them: connected, and not a byte of a request until the header deadline.
	const TSharedRef<TArray<FSocket*>> Held = MakeShared<TArray<FSocket*>>();
	for (int32 Index = 0; Index < HeldConnections; ++Index)
	{
		if (FSocket* Socket = McpRemoteDoorTest::Connect(Config.Port))
		{
			Held->Add(Socket);
		}
	}
	TestEqual(TEXT("the door took every held connection"), Held->Num(), HeldConnections);
	ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(0.5f));   // each one reaches a handler
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Held, Config]() {
		// One short job for each of the engine's shared workers: they all start at once while none of them is held.
		const int32 Workers = GThreadPool ? GThreadPool->GetNumThreads() : 0;
		const TSharedRef<std::atomic<int32>> Started = MakeShared<std::atomic<int32>>(0);
		const double Asked = FPlatformTime::Seconds();
		for (int32 Index = 0; Index < Workers; ++Index)
		{
			Async(EAsyncExecution::ThreadPool, [Started]() { Started->fetch_add(1); });
		}
		while (Started->load() < Workers && FPlatformTime::Seconds() - Asked < 4.0)
		{
			FPlatformProcess::Sleep(0.01f);
		}
		const double Took = FPlatformTime::Seconds() - Asked;
		TestTrue(FString::Printf(TEXT("all %d of the engine's shared workers took a job within 2 s while the door held %d ")
			TEXT("connections (%d did, in %.2f s)"), Workers, Held->Num(), Started->load(), Took),
			Workers > 0 && Started->load() == Workers && Took < 2.0);
		TestTrue(TEXT("and the door answered a request meanwhile"), McpRemoteDoorTest::Answers(Config.Port, Config.Authority));
		for (FSocket* Socket : *Held)
		{
			McpRemoteDoorTest::Release(Socket);
		}
		Held->Empty();
		return true;
	}));
	// The held connections' handlers end at the header deadline (5 s), so the next test finds the door's slots free.
	ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(5.5f));
	return true;
}
#endif
