// McpDailyPlayTests.cpp — the daily calls (McpDailyCallsTests.cpp) of a Play: started, stepped, resumed, the player walked by a
// key and followed, an actor of the running game moved and read, and stopped, all in one script.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMeshActor.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyPlayTest, "EngineWire.Daily.Play", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyPlayTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddInfo(TEXT("A Play runs already: nothing to test on."));
        return true;
    }
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    Daily->Start(TEXT(R"(
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_A" :location (list 0 0 300000))
(control_editor.play :control "play")
(let steps (control_editor.set_game_speed :control "step_frame" :steps 3))
(control_editor.play :control "resume" :unpauseGame true)
(let walk (control_actor.get_transform :readMode "motion" :actorName "PlayerPawn" :durationSeconds 1 :intervalSeconds 0.5 :inputs (list (obj :key "W" :atSeconds 0.1 :holdSeconds 0.6))))
(let first (nth walk.samples 0))
(let last (nth walk.samples (- (len walk.samples) 1)))
(let dx (- last.location.x first.location.x))
(let dy (- last.location.y first.location.y))
(control_actor.set_transform :transformMode "location" :actorName "DAILY_A" :location (list 0 0 300500))
(let moved (control_actor.get_transform :actorName "DAILY_A"))
(let seen (inspect.runtime_report :actorName "DAILY_A"))
(control_editor.play :control "stop")
(return (list steps.steps (> (+ (* dx dx) (* dy dy)) 10000) walk.endedBecause moved.location.z (len seen.actors)))
)"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Until = FPlatformTime::Seconds() + 90.0]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("the script answers"), Daily->IsDone());
        const FString Read = Daily->Finish();
        if (!Daily->bOff)
        {
            TestEqual(TEXT("three frames, a player who walks, an actor moved in the game"), Read, FString(TEXT("3 1 duration 300500 1")));
        }
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Until = FPlatformTime::Seconds() + 120.0]() -> bool
    {
        if (McpHandlerUtils::IsPlaySessionRunning() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestFalse(TEXT("the Play is over"), McpHandlerUtils::IsPlaySessionRunning());
        const AStaticMeshActor* Placed = Daily->Actor<AStaticMeshActor>(TEXT("_A"));
        TestTrue(TEXT("and the level's own actor stands where it was put"), Placed && Placed->GetActorLocation().Equals(FVector(0.0, 0.0, 300000.0), 0.1));
        return true;
    }));
    return true;
}
#endif
