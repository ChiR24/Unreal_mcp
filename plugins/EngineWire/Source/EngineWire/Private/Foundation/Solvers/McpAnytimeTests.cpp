// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/McpAnytime.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include <atomic>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAnytimeTest, "EngineWire.Foundation.Solvers.Anytime",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Runs the game thread's queue until Done, or for at most Seconds.
void PumpUntil(const TFunctionRef<bool()> Done, double Seconds)
{
    const double Ends = FPlatformTime::Seconds() + Seconds;
    while (!Done() && FPlatformTime::Seconds() < Ends)
    {
        FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
        FPlatformProcess::Sleep(0.001f);
    }
}
} // namespace

// Known answers: on the game thread a hop runs at once and is metered; from a worker it runs on the game thread when that
// thread takes it, metered into the worker's scope; and a hop the game thread does not take in time is abandoned and
// never runs, even once the game thread gets to it.
bool FMcpAnytimeTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpAnytime::FMeter Here;
    {
        const McpAnytime::FMeterScope Scope(Here);
        bool bRan = false;
        TestTrue(TEXT("on the game thread a hop runs at once"), McpAnytime::OnGameThread([&bRan]() { bRan = true; }) && bRan);
    }
    TestEqual(TEXT("and is metered"), Here.Hops, 1);

    McpAnytime::FMeter There;
    std::atomic<bool> bOnGame{false};
    TFuture<bool> Taken = Async(EAsyncExecution::Thread, [&There, &bOnGame]() {
        const McpAnytime::FMeterScope Scope(There);
        return McpAnytime::OnGameThread([&bOnGame]() {
            bOnGame = IsInGameThread();
            FPlatformProcess::Sleep(0.01f);
        });
    });
    PumpUntil([&Taken]() { return Taken.IsReady(); }, 10.0);
    TestTrue(TEXT("a worker's hop is taken"), Taken.IsReady() && Taken.Get());
    TestTrue(TEXT("and runs on the game thread"), bOnGame.load());
    TestTrue(TEXT("metered into the worker's scope"), There.Hops == 1 && There.MaxMs >= 9.0 && There.TotalMs >= There.MaxMs);

    // The game thread busy past the hop's timeout: the worker gives up and the hop, run later, does nothing.
    TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> bLate = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
    TFuture<bool> Left = Async(EAsyncExecution::Thread, [bLate]() { return McpAnytime::OnGameThread([bLate]() { *bLate = true; }, 0.05); });
    Left.Wait();
    TestFalse(TEXT("a hop not taken in time is abandoned"), Left.Get());
    PumpUntil([]() { return false; }, 0.2);
    TestFalse(TEXT("and never runs"), bLate->load());
    return true;
}
#endif
