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

// How many of the engine's shared workers (GThreadPool) run a job at once within Seconds. Each job stays on its worker
// until the count is taken, so a free worker that ran the jobs one after another counts once. Every job has ended
// (or 4 s more have passed) when this returns, so one count does not reach into the next.
int32 WorkersAtOnce(double Seconds)
{
	const int32 Workers = GThreadPool ? GThreadPool->GetNumThreads() : 0;
	const TSharedRef<std::atomic<int32>> Started = MakeShared<std::atomic<int32>>(0);
	const TSharedRef<std::atomic<int32>> Ended = MakeShared<std::atomic<int32>>(0);
	const TSharedRef<std::atomic<bool>> Release = MakeShared<std::atomic<bool>>(false);
	const double Until = FPlatformTime::Seconds() + Seconds;
	for (int32 Index = 0; Index < Workers; ++Index)
	{
		Async(EAsyncExecution::ThreadPool, [Started, Ended, Release, Until]()
		{
			Started->fetch_add(1);
			while (!Release->load() && FPlatformTime::Seconds() < Until + 2.0)
			{
				FPlatformProcess::Sleep(0.001f);
			}
			Ended->fetch_add(1);
		});
	}
	while (Started->load() < Workers && FPlatformTime::Seconds() < Until)
	{
		FPlatformProcess::Sleep(0.01f);
	}
	const int32 AtOnce = Started->load();
	Release->store(true);
	while (Ended->load() < Workers && FPlatformTime::Seconds() < Until + 4.0)
	{
		FPlatformProcess::Sleep(0.01f);
	}
	return AtOnce;
}
}

bool FMcpRemoteDoorThreadsTest::RunTest(const FString& Parameters)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bEnabled || !McpRemoteDoorTest::Answers(Config.Port, Config.Authority))
	{
		AddWarning(TEXT("Not checked: remote access is not on here, or its door does not answer (another program may hold its port)."));
		return true;
	}
	// The engine runs some of its own work on these workers too, so the count with the door idle is the bar.
	const int32 Idle = WorkersAtOnce(1.5);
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
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Held, Config, Idle]() {
		const int32 WhileHeld = WorkersAtOnce(1.5);
		TestTrue(FString::Printf(TEXT("as many of the engine's shared workers ran a job at once while the door held %d ")
			TEXT("connections (%d) as with the door idle (%d)"), Held->Num(), WhileHeld, Idle), Idle > 0 && WhileHeld >= Idle);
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
