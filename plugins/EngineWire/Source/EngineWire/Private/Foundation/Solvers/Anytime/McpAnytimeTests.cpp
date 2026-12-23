// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/Anytime/McpAnytime.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Requests/McpLateReply.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/TextRenderActor.h"
#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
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
    McpAnytime::Launch(Launched, {TEXT("anytime-solve"), TEXT("anytime test")}, [Where]() { *Where = IsInGameThread() ? -1 : 1; McpAnytime::OnGameThread([]() {}); },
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
            Meter, {TEXT("anytime-caller"), TEXT("anytime test")},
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAnytimeBracketsTest, "EngineWire.Foundation.Solvers.Anytime.Brackets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// What a commit saw of the call it works for, and what it kept for a later reply about the text it placed.
struct FCommitSeen
{
    McpAnytime::FMeter Meter;
    FString Open;
    bool bByMcp = false;
    TSharedPtr<FJsonObject> Kept = MakeShared<FJsonObject>();
};

TSharedRef<FCommitSeen, ESPMode::ThreadSafe> LaunchFor(const FString& RequestId, const TWeakObjectPtr<UWorld>& Level)
{
    const TSharedRef<FCommitSeen, ESPMode::ThreadSafe> Seen = MakeShared<FCommitSeen, ESPMode::ThreadSafe>();
    McpAnytime::Launch(Seen->Meter, {RequestId, TEXT("anytime test")}, []() {}, [Seen, RequestId, Level]() {
        Seen->Open = McpChangeJournal::JournalState().RequestId;
        Seen->bByMcp = McpChangeJournal::CurrentBy() == McpChangeJournal::JournalByMcp;
        if (UWorld* World = Level.Get()) World->SpawnActor<ATextRenderActor>();
        McpKeepForLaterReply(RequestId, Seen->Kept);
    });
    return Seen;
}

bool SaysPlaceholder(const TSharedPtr<FJsonObject>& Result)
{
    const TArray<TSharedPtr<FJsonValue>>* Lines = nullptr;
    return Result.IsValid() && Result->TryGetArrayField(TEXT("warnings"), Lines) &&
        Lines->ContainsByPredicate([](const TSharedPtr<FJsonValue>& Line) { return Line->AsString().Contains(TEXT("still reads the engine default")); });
}
} // namespace

// Known answers: a commit runs in the brackets of the call it was launched for, so what it changes is this server's and
// what is wrong with it can be told (a new text that still reads "Text"), by a reply sent later too and by the reply a
// script takes of a step. Taken by the game thread inside another request's dispatch (an engine wait in that request), it
// waits for the editor's next tick, in brackets of its own. Run in none, a compile's moves counted as the user's own edit
// and its reply had no undo block and no word about them.
bool FMcpAnytimeBracketsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("AnytimeBrackets")), nullptr, true);
    if (!TestNotNull(TEXT("the subsystem"), Bridge) || !TestNotNull(TEXT("a level"), World))
    {
        return false;
    }
    const TSharedRef<FCommitSeen, ESPMode::ThreadSafe> Own = LaunchFor(TEXT("anytime-own"), World);
    PumpUntil([Own]() { return !Own->Open.IsEmpty(); }, 10.0);
    TestEqual(TEXT("a commit runs in its call's brackets"), Own->Open, FString(TEXT("anytime-own")));
    TestTrue(TEXT("what it changes is this server's"), Own->bByMcp);
    TestTrue(TEXT("and what is wrong with it is kept for the reply"), SaysPlaceholder(Own->Kept));

    // A script's step: its reply is captured, not sent.
    McpAnytime::FMeter Step;
    FMcpResponseCaptureRegistry& Capture = FMcpResponseCaptureRegistry::Get();
    Capture.Begin(TEXT("anytime-step"), false);
    McpAnytime::Launch(Step, {TEXT("anytime-step"), TEXT("anytime test")}, []() {}, [Bridge, World]() {
        World->SpawnActor<ATextRenderActor>();
        Bridge->SendAutomationResponse(nullptr, TEXT("anytime-step"), true, TEXT("placed"), nullptr);
    });
    PumpUntil([&Capture]() { return Capture.HasReply(TEXT("anytime-step")); }, 10.0);
    const FMcpCapturedResponse Taken = Capture.End(TEXT("anytime-step"));
    TestTrue(TEXT("a step's late reply comes inside its request"), Taken.bCaptured && Taken.bInRequest);
    TestTrue(TEXT("and says what is wrong with what it placed"), SaysPlaceholder(Taken.Result));

    const TSharedRef<TSharedPtr<FCommitSeen, ESPMode::ThreadSafe>> Late = MakeShared<TSharedPtr<FCommitSeen, ESPMode::ThreadSafe>>();
    const TSharedRef<bool> bInside = MakeShared<bool>(true);
    Bridge->RunLatentReply(TEXT("anytime-open"), TEXT("anytime test"), [Late, bInside, World]() {
        *Late = LaunchFor(TEXT("anytime-late"), World);
        PumpUntil([]() { return false; }, 0.5);
        *bInside = !(*Late)->Open.IsEmpty();
    });
    if (!TestTrue(TEXT("a commit launched inside another request's dispatch"), Late->IsValid()))
    {
        return false;
    }
    TestFalse(TEXT("does not run in it, though the game thread took it there"), *bInside);
    const double Until = FPlatformTime::Seconds() + 10.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Late, World, Until]() {
        if ((*Late)->Open.IsEmpty() && FPlatformTime::Seconds() < Until)
        {
            return false; // the editor's next tick runs it
        }
        TestEqual(TEXT("but on a later tick, in brackets of its own"), (*Late)->Open, FString(TEXT("anytime-late")));
        World->DestroyWorld(false);
        return true;
    }));
    return true;
}
#endif
