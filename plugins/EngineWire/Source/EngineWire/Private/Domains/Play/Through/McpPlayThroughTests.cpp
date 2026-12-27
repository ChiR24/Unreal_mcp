// McpPlayThroughTests.cpp: what counts as getting on, judged on a player fed by hand; and the call itself in a Play, where the
// player is shut in between four walls first and then has all the room there is.

#include "Domains/Play/Through/McpPlayThroughProgress.h"
#include "Domains/Play/Trail/McpPlayTrail.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Testing/McpIsolatedTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/TextRenderComponent.h"
#include "Domains/Play/McpPlaySession.h"
#include "Engine/TextRenderActor.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Engine/World.h"
#include "Misc/App.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayThroughProgressTest, "EngineWire.Play.ThroughProgress", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyPlayThroughTest, "EngineWire.Daily.PlayThrough", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPlayThroughProgressTest::RunTest(const FString& Parameters)
{
    using namespace McpPlayThrough;
    (void)Parameters;
    FProgress Way;
    Way.StuckSeconds = 5.0;
    double Clock = 0.0;
    int32 Made = 0;
    const auto Play = [&](double Seconds, TFunctionRef<FVector(double)> Where, ELook Look = ELook::Running)
    {
        for (double T = 0.0; T < Seconds; T += 0.1)
        {
            Clock += 0.1;
            Made += Way.See(Clock, Look, TEXT("L_One"), Where(T), false) ? 1 : 0;
        }
    };
    const auto LastKind = [&Way] { return FString(Way.Stops.Num() > 0 ? Way.Stops.Last().Kind() : TEXT("none")); };

    Play(10.0, [](double T) { return FVector(300.0 * T, 0.0, 90.0); });
    TestEqual(TEXT("a player who walks on is not held up"), Way.Stops.Num(), 0);
    Play(20.0, [](double T) { return FVector(2990.0, 0.0, 90.0 + 120.0 * FMath::Abs(FMath::Sin(T * 3.0))); });
    TestEqual(TEXT("one who jumps at a door is, once"), Made, 1);
    TestTrue(TEXT("he stands there"), LastKind() == TEXT("standing") && Way.IsStopped() && FMath::IsNearlyEqual(Way.Stops.Last().Where.X, 2990.0, 1.0));
    Play(4.0, [](double T) { return FVector(3000.0 + 300.0 * T, 0.0, 90.0); });
    TestTrue(TEXT("the door opened after twenty seconds"), !Way.IsStopped() && Way.Stops.Last().bWentOn && FMath::IsNearlyEqual(Way.Stops.Last().Seconds, 20.0, 1.5));

    // To the gap at 4200 and put back to 3000, every two seconds.
    Play(12.0, [](double T) { return FVector(3000.0 + 590.0 * FMath::Fmod(T, 2.0), 0.0, 90.0); });
    TestTrue(FString::Printf(TEXT("a gap that kills him again and again: %s, %d times"), *LastKind(), Way.PutBack), Way.Stops.Num() == 2 && LastKind() == TEXT("put_back") && Way.Stops.Last().PutBack >= 3);
    Play(3.0, [](double T) { return FVector(4300.0 + 300.0 * T, 0.0, 90.0); });
    Play(9.0, [](double T) { return FVector(4600.0 + 300.0 * FMath::Sin(T), 0.0, 90.0); });
    TestTrue(FString::Printf(TEXT("one who runs to and fro goes round: %s"), *LastKind()), Way.Stops.Num() == 3 && LastKind() == TEXT("going_round"));
    Play(1.0, [](double T) { return FVector(6000.0 + 300.0 * T, 0.0, 90.0); });
    Play(8.0, [](double) { return FVector(6290.0, 0.0, 90.0); }, ELook::Paused);
    TestTrue(FString::Printf(TEXT("a menu that holds the game: %s"), *LastKind()), Way.Stops.Num() == 4 && LastKind() == TEXT("paused"));

    FProgress Lap;
    for (Clock = 0.1; Clock < 30.0; Clock += 0.1)
    {
        Lap.See(Clock, ELook::Running, TEXT("L_Track"), 9000.0 * FVector(FMath::Cos(Clock), FMath::Sin(Clock), 0.0), false, 9000.0);
    }
    TestEqual(TEXT("a car nine metres on at every look, lap after lap, is put back by nobody"), Lap.PutBack, 0);

    TSet<FString> Known;
    TestEqual(TEXT("at first every text is new, but a number says nothing"), NewTexts({TEXT("1:30 LEFT"), TEXT("WAIT FOR IT"), TEXT("42")}, Known).Num(), 2);
    TestEqual(TEXT("a clock that counts is not"), NewTexts({TEXT("1:28 LEFT"), TEXT("WAIT FOR IT"), TEXT("43")}, Known).Num(), 0);
    TestEqual(TEXT("the next line of a scene is"), FString::Join(NewTexts({TEXT("1:26 LEFT"), TEXT("It works on my machine.")}, Known), TEXT("|")), FString(TEXT("It works on my machine.")));
    TestEqual(TEXT("and one that blinks comes once"), NewTexts({TEXT("WAIT FOR IT")}, Known).Num(), 0);
    return true;
}

bool FMcpDailyPlayThroughTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddInfo(TEXT("A Play runs already: nothing to test on."));
        return true;
    }
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    Daily->Start(TEXT(R"ew((let cube "/Engine/BasicShapes/Cube.Cube")
(control_actor.spawn :spawnKind "class" :meshPath cube :actorName "DAILY_A" :location (list 300 0 300000) :scale (list 0.5 8 8))
(control_actor.spawn :spawnKind "class" :meshPath cube :actorName "DAILY_B" :location (list -300 0 300000) :scale (list 0.5 8 8))
(control_actor.spawn :spawnKind "class" :meshPath cube :actorName "DAILY_P" :location (list 0 300 300000) :scale (list 8 0.5 8))
(control_actor.spawn :spawnKind "class" :meshPath cube :actorName "DAILY_Q" :location (list 0 -300 300000) :scale (list 8 0.5 8))
(control_editor.play :control "play")
(control_actor.set_transform :transformMode "location" :actorName "PlayerPawn" :location (list 0 0 300000))
(let shut (control_editor.play_through :hold (list "W") :seconds 15 :stuckSeconds 2 :giveUpSeconds 3 :groundCm 100 :pictures false))
(let stop (nth shut.stops 0))
(control_actor.set_transform :transformMode "location" :actorName "PlayerPawn" :location (list 20000 20000 300000))
(let free (control_editor.play_through :hold (list "W") :seconds 3 :stuckSeconds 2 :pictures false))
(let nokey (try (control_editor.play_through :hold (list "Whatever") :seconds 3) "refused"))
(control_editor.play :control "stop")
(return (list shut.ended (len shut.stops) stop.kind (contains (try stop.against "") "DAILY") shut.gotOn free.ended free.gotOn (len free.stops) nokey (contains (str (try shut.textsTooShort "")) "BRIDGE"))))ew"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Theirs = McpPlayTrail::Known().Num(), Popup = TWeakObjectPtr<ATextRenderActor>(), bCame = false, Frames = 0, Until = FPlatformTime::Seconds() + 90.0]() mutable -> bool
    {
        // A popup before the player's eyes for one second of the run shut in, which gives up after three and a little.
        UWorld* const World = McpHandlerUtils::GetPlayWorld();
        if (const APlayerController* Player = !bCame && World && World->GetRealTimeSeconds() > 1.5 ? World->GetFirstPlayerController() : nullptr)
        {
            FVector Eye;
            FRotator Facing;
            Player->GetPlayerViewPoint(Eye, Facing);
            Popup = World->SpawnActor<ATextRenderActor>(Eye + 200.0 * Facing.Vector(), Facing);
            bCame = Popup.IsValid();
            if (bCame)
            {
                Popup->GetTextRender()->SetText(FText::FromString(TEXT("THE BRIDGE IS OUT, TAKE THE TUNNEL")));
            }
        }
        Frames += Popup.IsValid() ? 1 : 0;
        if (Popup.IsValid() && World && World->GetRealTimeSeconds() > 2.5)
        {
            Popup->Destroy();
        }
        if ((!Daily->IsDone() || McpHandlerUtils::IsPlaySessionRunning()) && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("the script answers"), Daily->IsDone());
        const FString Read = Daily->Finish();
        const int32 Told = Frames < 5 ? 2 : 0; // drawn by the processor alone, that second is a frame or two: the popup is not judged
        TestEqual(TEXT("shut in, the player stands at a wall till the call gives up, and a popup of a second is told; with room, they get on"), Read.LeftChop(Told), FString(Daily->bOff ? TEXT("") : TEXT("stuck 1 standing 1 0 seconds 1 0 refused 1")).LeftChop(Told));
        TestEqual(TEXT("a call's own Play is not told as the user's"), McpPlayTrail::Known().Num(), Theirs);
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayThroughCancelTest, "EngineWire.Play.ThroughScriptCancel",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPlayThroughCancelTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    if (McpHandlerUtils::IsPlaySessionRunning() || GEditor->IsPlaySessionRequestQueued()) return true;
    // Separate request ids: the script being cancelled must not stop the Play it borrowed.
    const TSharedRef<FMcpDaily> Owner = MakeShared<FMcpDaily>(*this);
    const TSharedRef<FMcpDaily> Client = MakeShared<FMcpDaily>(*this);
    Owner->Start(TEXT(R"((control_editor.play :control "play"))"));
    const double Until = FPlatformTime::Seconds() + 90.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Owner, Client, Until]() {
        if (!Owner->IsDone() && FPlatformTime::Seconds() < Until) return false;
        Owner->Finish();
        if (Owner->bOff || !TestTrue(TEXT("test started Play"), McpPlaySession::StartedByRequest(Owner->Name))) return true;
        Client->bStops = true;
        Client->Start(TEXT(R"((control_editor.play_through :hold (list "W") :seconds 120 :fps 60 :pictures false))"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Client, Frame = uint64(0)]() mutable {
        if (!Client->bStops) return true;
        if (!Frame) Frame = GFrameCounter + 3;
        if (GFrameCounter < Frame) return false;
        UEngineWireSubsystem* Bridge = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
        TestTrue(TEXT("the parent can be cancelled"), Bridge->CancelAutomationRequest(Client->Name));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Owner, Client, Until, WasFixed = FApp::UseFixedTimeStep(), WasDelta = FApp::GetFixedDeltaTime()]() {
        if (!Client->bStops) return true;
        if (!Client->IsDone() && FPlatformTime::Seconds() < Until) return false;
        Client->Finish();
        TestEqual(TEXT("parent cancelled"), Client->ErrorCode, FString(TEXT("CANCELLED")));
        TestTrue(TEXT("the child restored the clock before the parent answered"),
                 FApp::UseFixedTimeStep() == WasFixed && FApp::GetFixedDeltaTime() == WasDelta);
        TestFalse(TEXT("the child is already released"), FMcpResponseCaptureRegistry::Get().IsCapturing(Client->Name + TEXT("#step1")));
        UWorld* World = McpHandlerUtils::GetPlayWorld();
        if (!TestTrue(TEXT("the original Play survives"), World && McpPlaySession::StartedByRequest(Owner->Name))) return true;
        const APlayerController* Player = World->GetFirstPlayerController();
        TestTrue(TEXT("the script let go of W"), Player && !Player->IsInputKeyDown(EKeys::W));
        Owner->Start(TEXT(R"((control_editor.play :control "stop"))"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Owner, Client, Until]() {
        if (!Client->bStops || !FMcpResponseCaptureRegistry::Get().IsCapturing(Owner->Name)) return true;
        if ((!Owner->IsDone() || McpHandlerUtils::IsPlaySessionRunning()) && FPlatformTime::Seconds() < Until + 30.0) return false;
        Owner->Finish();
        TestFalse(TEXT("the test ended its Play"), McpHandlerUtils::IsPlaySessionRunning());
        return true;
    }));
    return true;
}
#endif
