// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Play/McpPlaySession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Swarm/McpLeases.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineWireSettings.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "HAL/PlatformTime.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
// A caller let in under the token settings as they are now: a call that waits is refused without one.
FMcpCapabilityPrincipal PlayAfterCaller()
{
    FMcpCapabilityPrincipal Caller;
    Caller.Identity = TEXT("after-play-caller");
    Caller.Scopes = {EMcpCapabilityScope::Admin};
    Caller.AuthorityRevision = McpCapabilityPrincipal::AuthorityRevision(*GetDefault<UEngineWireSettings>());
    return Caller;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayAfterTest, "EngineWire.Play.AfterPlay",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A queue of its own beside a real Play: a call that waits for the end of Play stays in it while others are served, and goes
// first once Play has ended, before one that was sent earlier.
bool FMcpPlayAfterTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("this test needs a Play of its own"));
        return false;
    }
    const TStrongObjectPtr<UEngineWireSubsystem> Queue(NewObject<UEngineWireSubsystem>());
    const TSharedRef<FString> Served = MakeShared<FString>();
    Queue->RegisterHandler(TEXT("after_play_test"), [Served](const FString& RequestId, const FString&, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket>)
    {
        *Served += RequestId + TEXT(" ");
        McpPrequeueGate::ForgetRequestPrincipal(RequestId);
        return true;
    });
    // One script a time, no Play while it runs, and one that waits for it holds nobody up.
    const TArray<McpPlaySession::FQueuedCall> Calls = {{TEXT("script-a"), true}, {TEXT("script-b"), true}, {TEXT("other"), false}, {TEXT("script-late"), true}, {TEXT("play"), false, true}};
    McpPlaySession::RunAfterPlay(TEXT("script-late"));
    TestEqual(TEXT("the first script goes, the second waits"), McpPlaySession::ServableNow(Calls, true, false), TArray<int32>{0, 2});
    TestEqual(TEXT("none goes while one runs"), McpPlaySession::ServableNow(Calls, true, true), TArray<int32>{2});
    TestEqual(TEXT("Play starts once no script runs"), McpPlaySession::ServableNow({Calls[4], Calls[0]}, true, false), TArray<int32>{0, 1});
    TestEqual(TEXT("once Play has ended the one that waited goes first"), McpPlaySession::ServableNow(Calls, false, false), TArray<int32>{3});
    TestEqual(TEXT("behind a script that runs it keeps nobody waiting"), McpPlaySession::ServableNow(Calls, false, true), TArray<int32>{2});
    // An edit that waits behind a waiting script comes after all of it, one before it goes first.
    const McpPlaySession::FQueuedCall Edit = {TEXT("edit-late")};
    McpPlaySession::RunAfterPlay(Edit.RequestId);
    TestEqual(TEXT("the edit waits for the script before it"), McpPlaySession::ServableNow({Calls[3], Edit, Calls[2]}, false, false), TArray<int32>{0});
    TestEqual(TEXT("to its last step, and the others go on"), McpPlaySession::ServableNow({Edit, Calls[2]}, false, true), TArray<int32>{1});
    TestEqual(TEXT("sent before the script it goes with it"), McpPlaySession::ServableNow({Edit, Calls[3], Calls[2]}, false, false), TArray<int32>{0, 1});
    McpPlaySession::RunAfterPlay(Edit.RequestId, false);
    McpPlaySession::RunAfterPlay(TEXT("script-late"), false);
    // As many as wait, the other calls keep their room.
    const TStrongObjectPtr<UEngineWireSubsystem> Full(NewObject<UEngineWireSubsystem>());
    const auto Admit = [&Full](const FString& Id, const bool bWaits)
    {
        McpPlaySession::RunAfterPlay(Id, bWaits);
        return Full->QueueAutomationRequest(Id, TEXT("after_play_test"), MakeShared<FJsonObject>(), nullptr);
    };
    int32 Admitted = 0;
    while (Admitted < 1000 && Admit(FString::Printf(TEXT("full-%d"), Admitted), true) == EAutomationQueueRejection::None)
    {
        ++Admitted;
    }
    TestTrue(FString::Printf(TEXT("%d wait before the queue is full of them"), Admitted), Admitted > 16 && Admitted < 1000);
    TestEqual(TEXT("and a call that does not wait is still admitted"), Admit(TEXT("full-other"), false), EAutomationQueueRejection::None);
    for (int32 Index = 0; Index <= Admitted; ++Index)
    {
        McpPlaySession::RunAfterPlay(FString::Printf(TEXT("full-%d"), Index), false);
    }
    McpPlaySession::RequestPlay();
    const double Until = FPlatformTime::Seconds() + 60.0;
    // Stage 0 waits for the game, 1 for a call served during it, 2 for its end, 3 for the rest: a call that comes while
    // something loads is put back and served a frame later.
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Queue, Served, Until, Stage = 0]() mutable -> bool
    {
        const auto Send = [&Queue](const TCHAR* Id, const bool bWaits)
        {
            if (bWaits)
            {
                McpPrequeueGate::RememberRequestPrincipal(Id, PlayAfterCaller());
                McpPlaySession::RunAfterPlay(Id);
            }
            Queue->QueueAutomationRequest(Id, TEXT("after_play_test"), MakeShared<FJsonObject>(), nullptr);
        };
        const bool bOver = FPlatformTime::Seconds() > Until;
        if (Stage == 0)
        {
            const UWorld* World = McpHandlerUtils::GetPlayWorld();
            if (!(World && World->HasBegunPlay()) && !bOver)
            {
                return false;
            }
            Send(TEXT("waits"), true);
            Send(TEXT("during"), false);
            Stage = 1;
        }
        if (Stage == 1)
        {
            Queue->ProcessPendingAutomationRequests();
            if (Served->IsEmpty() && !bOver)
            {
                return false;
            }
            TestEqual(TEXT("while Play runs the others are served"), *Served, FString(TEXT("during ")));
            TestTrue(TEXT("and it waits in the queue"), Queue->IsAutomationRequestWaiting(TEXT("waits")));
            GEditor->RequestEndPlayMap();
            Stage = 2;
            return false;
        }
        if (Stage == 2)
        {
            if (McpHandlerUtils::IsPlaySessionRunning() && !bOver)
            {
                return false;
            }
            Send(TEXT("next"), false);
            Send(TEXT("late"), true);
            Stage = 3;
        }
        Queue->ProcessPendingAutomationRequests();
        if (!Served->Contains(TEXT("next")) && !bOver)
        {
            return false;
        }
        TestEqual(TEXT("once it has ended those that wait go first"), *Served, FString(TEXT("during waits late next ")));
        TestFalse(TEXT("and wait no longer"), McpPlaySession::RunsAfterPlay(TEXT("waits")) || McpPlaySession::RunsAfterPlay(TEXT("late")));
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayAfterAskedAgainTest, "EngineWire.Play.AfterPlayAskedAgain",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A call that waited is asked again as it starts: its token settings may have changed since, or another caller leased what
// it names. And only a call that can wait may: not one about the Play that runs now.
bool FMcpPlayAfterAskedAgainTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("this test needs an editor without a Play"));
        return false;
    }
    const FString Id = TEXT("after-play-asked-again"), Action = TEXT("after_play_test"), Other = TEXT("after-play-other");
    const FString Stale = TEXT("REAUTHENTICATION_REQUIRED");
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("assetPath"), TEXT("/Game/McpAfterPlayTest/BP_Door"));
    const auto CodeNow = [&]
    {
        McpPrequeueGate::RememberRequestPrincipal(Id, PlayAfterCaller());
        const FString Code = McpPrequeueGate::StillAllowed(Id, Action, Payload).ErrorCode;
        McpPrequeueGate::ForgetRequestPrincipal(Id);
        return Code;
    };
    TestEqual(TEXT("with nothing changed it runs"), CodeNow(), FString());
    TestEqual(TEXT("with no caller on record it does not"), McpPrequeueGate::StillAllowed(Id, Action, Payload).ErrorCode, Stale);
    McpLeases::FLease Lease;
    TArray<McpLeases::FLease> InTheWay;
    TestTrue(TEXT("another caller leases the folder"), McpLeases::Acquire(Other, {TEXT("/Game/McpAfterPlayTest")}, 60.0, FString(), Lease, InTheWay));
    TestEqual(TEXT("which stops it"), CodeNow(), FString(TEXT("LEASE_HELD")));
    McpLeases::Release(Other, Lease.Id);

    bool bRan = false;
    const TStrongObjectPtr<UEngineWireSubsystem> Queue(NewObject<UEngineWireSubsystem>());
    Queue->RegisterHandler(Action, [&bRan](const FString&, const FString&, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket>)
    {
        bRan = true;
        return true;
    });
    FMcpCapabilityPrincipal Before = PlayAfterCaller();
    ++Before.AuthorityRevision;
    const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&]
    {
        McpPrequeueGate::RememberRequestPrincipal(Id, Before);
        McpPlaySession::RunAfterPlay(Id);
        Queue->QueueAutomationRequest(Id, Action, Payload, nullptr);
        Queue->ProcessPendingAutomationRequests();
    });
    McpPrequeueGate::ForgetRequestPrincipal(Id);
    TestEqual(TEXT("the queue refuses one let in under other token settings"), Reply.ErrorCode, Stale);
    TestFalse(TEXT("nothing ran, and it waits no longer"), bRan || McpPlaySession::RunsAfterPlay(Id));

    const auto IsAboutThisPlay = [this](const TCHAR* Capability, const TCHAR* DispatchTarget)
    {
        const FMcpCapabilityRecord* Record = FMcpCanonicalRecordIndex::Get().FindById(Capability);
        return TestNotNull(Capability, Record) && McpIsAboutThisPlay(*Record, DispatchTarget);
    };
    TestTrue(TEXT("stop cannot wait for the Play it ends"), IsAboutThisPlay(TEXT("control_editor.play"), TEXT("stop")));
    TestTrue(TEXT("nor a frame of the running game"), IsAboutThisPlay(TEXT("control_editor.set_game_speed"), TEXT("step_frame")));
    TestFalse(TEXT("the next Play can"), IsAboutThisPlay(TEXT("control_editor.play"), TEXT("play")));
    TestFalse(TEXT("and so can a new actor"), IsAboutThisPlay(TEXT("control_actor.spawn"), TEXT("spawn")));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
