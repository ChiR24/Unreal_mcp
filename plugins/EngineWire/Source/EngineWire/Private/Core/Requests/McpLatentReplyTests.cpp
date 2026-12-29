#include "EngineWireSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Editor.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedSlowTask.h"
#include "Tests/AutomationCommon.h"

namespace
{
/** Whose brackets each latent work ran in, and whether it ran while the outer request's were still open. */
struct FLatentSeen
{
    FString Own, Step, Other, Lookalike;
    FString OwnWork, OthersWork, StepsWork; // what the editor is said to do, to each of them
    bool bOtherInside = false;
    bool bLookalikeInside = false;
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLatentReplyCallerTest, "EngineWire.Core.Requests.LatentReplyKeepsItsCaller",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// One request's late work is run while another request's brackets are open (an engine wait in that request ran the
// continuation): the work of the open request and of the steps the server recorded for it runs at once inside them;
// another request's runs on a later tick, in brackets of its own, as does one whose id only reads as a step of it.
bool FMcpLatentReplyCallerTest::RunTest(const FString&)
{
    UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("the subsystem"), Bridge))
    {
        return false;
    }
    const TSharedRef<FLatentSeen> Seen = MakeShared<FLatentSeen>();
    const auto Open = []() { return McpChangeJournal::JournalState().RequestId; };
    McpPrequeueGate::RememberRequestPrincipal(TEXT("latent-open"), FMcpCapabilityPrincipal());
    McpPrequeueGate::RememberStepPrincipal(TEXT("latent-open#step2"), TEXT("latent-open"), FMcpCapabilityPrincipal());
    Bridge->RunLatentReply(TEXT("latent-open"), TEXT("latent test"), [Bridge, Seen, Open]() {
        Seen->OwnWork = EngineWire::DescribeEditorWork(TEXT("latent-open"));
        Seen->OthersWork = EngineWire::DescribeEditorWork(TEXT("latent-other"));
        Bridge->RunLatentReply(TEXT("latent-open"), TEXT("latent test"), [Seen, Open]() { Seen->Own = Open(); });
        Bridge->RunLatentReply(TEXT("latent-open#step2"), TEXT("latent test"), [Seen, Open]() { Seen->Step = Open(); });
        Bridge->RunLatentReply(TEXT("latent-other"), TEXT("latent test"), [Seen, Open]() { Seen->Other = Open(); });
        Bridge->RunLatentReply(TEXT("latent-open#step3"), TEXT("latent test"), [Seen, Open]() { Seen->Lookalike = Open(); });
        Seen->bOtherInside = !Seen->Other.IsEmpty();
        Seen->bLookalikeInside = !Seen->Lookalike.IsEmpty();
    });
    Bridge->RunLatentReply(TEXT("latent-open#step2"), TEXT("latent step"), [Seen]() { Seen->StepsWork = EngineWire::DescribeEditorWork(TEXT("latent-open")); });
    McpPrequeueGate::ForgetRequestPrincipal(TEXT("latent-open#step2"));
    McpPrequeueGate::ForgetRequestPrincipal(TEXT("latent-open"));
    TestTrue(TEXT("late work is told to its caller: ") + Seen->OwnWork, Seen->OwnWork.StartsWith(TEXT("working on latent test for ")));
    TestTrue(TEXT("and to one that waits for it: ") + Seen->OthersWork, Seen->OthersWork.StartsWith(TEXT("busy with latent test for ")));
    TestFalse(TEXT("a script's own step is told by the script: ") + Seen->StepsWork, Seen->StepsWork.Contains(TEXT("latent step")));
    TestFalse(TEXT("and none once it is done"), EngineWire::DescribeEditorWork(TEXT("latent-other")).Contains(TEXT("latent")));
    TestEqual(TEXT("the open request's own work runs at once, in its brackets"), Seen->Own, FString(TEXT("latent-open")));
    TestEqual(TEXT("so does a step of it"), Seen->Step, FString(TEXT("latent-open")));
    TestFalse(TEXT("another request's work does not run inside them"), Seen->bOtherInside);
    TestFalse(TEXT("nor work under an id that only reads as a step of it"), Seen->bLookalikeInside);
    const double Until = FPlatformTime::Seconds() + 10.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Seen, Until]() {
        if ((Seen->Other.IsEmpty() || Seen->Lookalike.IsEmpty()) && FPlatformTime::Seconds() < Until)
        {
            return false; // the editor's next tick runs it
        }
        TestEqual(TEXT("it runs on a later tick, in brackets of its own"), Seen->Other, FString(TEXT("latent-other")));
        TestEqual(TEXT("and so does the lookalike's"), Seen->Lookalike, FString(TEXT("latent-open#step3")));
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNoProgressWindowTest, "EngineWire.Core.Requests.NoProgressWindow",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What a call does puts no progress window up, dispatched or answering later; the editor's own work does again after it.
bool FMcpNoProgressWindowTest::RunTest(const FString&)
{
    bool bAtOnce = true;
    const TSharedRef<bool> bLater = MakeShared<bool>(true);
    const auto SlowTask = [](bool& bOutShown)
    {
        FScopedSlowTask Task(1.0f, FText::GetEmpty());
        Task.MakeDialog();
        bOutShown = GIsSlowTask;
    };
    UEngineWireSubsystem* Subsystem = NewObject<UEngineWireSubsystem>();
    Subsystem->RegisterHandler(TEXT("progress_window_fixture"),
        [&](const FString&, const FString&, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket>) { SlowTask(bAtOnce); return true; });
    Subsystem->QueueAutomationRequest(TEXT("progress-window-test"), TEXT("progress_window_fixture"), MakeShared<FJsonObject>(), nullptr);
    Subsystem->ProcessPendingAutomationRequests();
    Subsystem->RunLatentReply(TEXT("progress-window-later"), TEXT("progress window test"), [SlowTask, bLater]() { SlowTask(*bLater); });
    TestFalse(TEXT("none while a call is dispatched"), bAtOnce);
    TestFalse(TEXT("none while it answers later"), *bLater);
    TestFalse(TEXT("and the editor may show one again"), GIsSilent);
    return true;
}
#endif
