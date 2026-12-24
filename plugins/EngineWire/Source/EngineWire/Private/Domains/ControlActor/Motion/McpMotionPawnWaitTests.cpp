// McpMotionPawnWaitTests.cpp — a measurement of the player sent while it has no pawn (Play has just begun, a menu's button
// opens a level) waits for the pawn and follows it from there; with none in spawnWaitSeconds it says so.

#include "Domains/Play/McpPlaySession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMotionPawnWaitTest, "EngineWire.ControlActor.MotionPawnWait",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMotionPawnWaitTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("this test needs a Play of its own"));
        return false;
    }
    McpPlaySession::RequestPlay();
    const auto Send = [](const FString& Id, double WaitFor)
    {
        const TSharedPtr<FJsonObject> Ask = MakeShared<FJsonObject>();
        Ask->SetStringField(TEXT("action"), TEXT("sample_motion"));
        Ask->SetStringField(TEXT("actorName"), TEXT("PlayerPawn"));
        Ask->SetNumberField(TEXT("durationSeconds"), 0.2);
        Ask->SetNumberField(TEXT("spawnWaitSeconds"), WaitFor);
        FMcpResponseCaptureRegistry::Get().Begin(Id, false);
        GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("control_actor"), Ask, nullptr);
    };
    const double Until = FPlatformTime::Seconds() + 60.0;
    // 0 waits for the player, who loses its pawn; 1 sends the measurement; 2 gives a pawn some frames later; 3 hears the reply.
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Send, Until, Stage = 0, Frame = uint64(0), Next = TWeakObjectPtr<APawn>()]() mutable -> bool
    {
        UWorld* World = McpHandlerUtils::GetPlayWorld();
        APlayerController* Player = World && World->HasBegunPlay() ? World->GetFirstPlayerController() : nullptr;
        const FString Comes = TEXT("motion-pawn-comes"), Never = TEXT("motion-pawn-never");
        FMcpResponseCaptureRegistry& Replies = FMcpResponseCaptureRegistry::Get();
        if ((!Player && Stage == 0 && FPlatformTime::Seconds() < Until) || GFrameCounter < Frame)
        {
            return false;
        }
        if (!TestNotNull(TEXT("a player"), Player) || !TestTrue(TEXT("in time"), FPlatformTime::Seconds() < Until))
        {
            GEditor->RequestEndPlayMap();
            return true;
        }
        Frame = GFrameCounter + 4;
        switch (Stage)
        {
        case 0:
            if (APawn* First = Player->GetPawn())
            {
                First->Destroy();
            }
            TestNull(TEXT("the player has no pawn"), Player->GetPawn());
            Send(Comes, 20.0);
            break;
        case 1:
            TestFalse(TEXT("the call waits"), Replies.HasReply(Comes));
            Next = World->SpawnActor<ADefaultPawn>(FVector(0.0, 0.0, 5000.0), FRotator::ZeroRotator);
            Player->Possess(Next.Get());
            break;
        case 2:
            if (!Replies.HasReply(Comes))
            {
                return false;
            }
            else
            {
                const FMcpCapturedResponse Reply = Replies.End(Comes);
                const TSharedPtr<FJsonObject>* Data = nullptr;
                const bool bData = Reply.Result.IsValid() && Reply.Result->TryGetObjectField(TEXT("data"), Data);
                TestTrue(FString::Printf(TEXT("the pawn that came is followed (%s)"), *Reply.Message), Reply.bSuccess && bData &&
                         (*Data)->GetNumberField(TEXT("sampleCount")) > 1.0 && (*Data)->GetStringField(TEXT("endedBecause")) == TEXT("duration"));
                const FString Followed = bData ? (*Data)->GetStringField(TEXT("actorName")) : FString();
                TestTrue(FString::Printf(TEXT("under its own name (%s)"), *Followed), Next.IsValid() && (Followed == Next->GetName() || Followed == Next->GetActorLabel()));
                Next->Destroy();
                Send(Never, 0.3);
            }
            break;
        default:
            if (!Replies.HasReply(Never))
            {
                return false;
            }
            const FMcpCapturedResponse Reply = Replies.End(Never);
            TestEqual(TEXT("with none to come it is refused"), Reply.ErrorCode, FString(TEXT("ACTOR_NOT_FOUND")));
            TestTrue(FString::Printf(TEXT("saying how long it waited (%s)"), *Reply.Message), Reply.Message.Contains(TEXT("the player had none in 0.")));
            GEditor->RequestEndPlayMap();
            return true;
        }
        ++Stage;
        return false;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until]() { return !McpHandlerUtils::IsPlaySessionRunning() || FPlatformTime::Seconds() > Until + 20.0; }));
    return true;
}
#endif
