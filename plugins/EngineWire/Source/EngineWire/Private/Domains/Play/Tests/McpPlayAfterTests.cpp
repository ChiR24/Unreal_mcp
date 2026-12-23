// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Play/McpPlaySession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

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
        return true;
    });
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
#endif // WITH_DEV_AUTOMATION_TESTS
