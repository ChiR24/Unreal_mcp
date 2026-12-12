// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/Anytime/McpAnytime.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/McpCapabilityPrincipal.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include <atomic>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAnytimeTest, "EngineWire.Foundation.Solvers.Anytime.Solve",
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
// never runs, even once the game thread gets to it; Launch works on a worker and commits on the game thread.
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

    // Launch: the work on a worker, the commit back on the game thread, both under the meter.
    McpAnytime::FMeter Launched;
    TSharedRef<std::atomic<int32>, ESPMode::ThreadSafe> Where = MakeShared<std::atomic<int32>, ESPMode::ThreadSafe>(0);
    McpAnytime::Launch(Launched, [Where]() { *Where = IsInGameThread() ? -1 : 1; McpAnytime::OnGameThread([]() {}); },
                       [Where]() { *Where = IsInGameThread() && Where->load() == 1 ? 2 : -2; });
    PumpUntil([Where]() { return Where->load() == 2 || Where->load() < 0; }, 10.0);
    TestEqual(TEXT("launched work runs on a worker and commits on the game thread"), Where->load(), 2);
    TestEqual(TEXT("its hops metered"), Launched.Hops, 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAnytimeCallerTest, "EngineWire.Foundation.Solvers.Anytime.Caller",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: a path-restricted caller that launches a solve is the active principal again in the work's hops and in
// the commit (a path outside its prefixes refused there, one inside allowed), and none is left active after the commit.
bool FMcpAnytimeCallerTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    FMcpCapabilityPrincipal Restricted;
    Restricted.Identity = TEXT("scoped:anytime-test");
    Restricted.AllowedPathPrefixes = {TEXT("/Game/Allowed")};
    // 1: the hop held the caller, 2: and the commit did too; negative: a check passed outside the caller's paths.
    TSharedRef<std::atomic<int32>, ESPMode::ThreadSafe> Seen = MakeShared<std::atomic<int32>, ESPMode::ThreadSafe>(0);
    McpAnytime::FMeter Meter;
    {
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&Restricted);
        McpAnytime::Launch(
            Meter,
            [Seen]() {
                McpAnytime::OnGameThread([Seen]() {
                    const bool bHeld = !McpCapabilityPrincipal::ActiveRequestPermitsPath(TEXT("/Game/Other/Map")) &&
                                       McpCapabilityPrincipal::ActiveRequestPermitsPath(TEXT("/Game/Allowed/Map"));
                    *Seen = bHeld ? 1 : -1;
                });
            },
            [Seen]() {
                const bool bHeld = McpCapabilityPrincipal::ActiveRequestIsPathRestricted() &&
                                   !McpCapabilityPrincipal::ActiveRequestPermitsPath(TEXT("/Game/Other/Map"));
                *Seen = Seen->load() == 1 && bHeld ? 2 : -2;
            });
    }
    TestNull(TEXT("the launching scope ended: no principal active"), McpCapabilityPrincipal::ActiveRequestPrincipal());
    PumpUntil([Seen]() { return Seen->load() == 2 || Seen->load() < 0; }, 10.0);
    TestEqual(TEXT("the caller is held to its paths in the work's hop and in the commit"), Seen->load(), 2);
    TestNull(TEXT("and none is left active after the commit"), McpCapabilityPrincipal::ActiveRequestPrincipal());
    return true;
}
#endif
