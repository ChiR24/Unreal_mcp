// McpDailyPlayTests.cpp — the daily calls (McpDailyCallsTests.cpp) of a Play: started, stepped, resumed, the player walked by a
// key and followed, an actor of the running game moved and read, a value set on a part of one, which works out what follows from
// it there as in the editor, and stopped, all in one script. And what is said of a running
// game: a recording is not ended by the time an earlier one was given, a frame costs what the clock says in slow motion too, and
// the game mode's classes are the running one's, which may be another than the level's. A script whose Play somebody ended, to start their own, changes nothing in theirs.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/Play/McpPlaySession.h"
#include "Engine/StaticMeshActor.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyPlayTest, "EngineWire.Daily.Play", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyRunningGameTest, "EngineWire.Daily.RunningGame", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyTheirPlayTest, "EngineWire.Daily.TheirPlay", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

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
(control_actor.spawn :spawnKind "class" :classPath "/Script/Engine.Character" :actorName "DAILY_S" :location (list 0 3000 300000))
(control_editor.play :control "play")
(let steps (control_editor.set_game_speed :control "step_frame" :steps 3))
(control_editor.console_command :command "pause")
(control_editor.play :control "resume")
(let walk (control_actor.get_transform :readMode "motion" :actorName "PlayerPawn" :durationSeconds 1 :intervalSeconds 0.5 :inputs (list (obj :key "W" :atSeconds 0.1 :holdSeconds 0.6))))
(let first (nth walk.samples 0))
(let last (nth walk.samples (- (len walk.samples) 1)))
(let dx (- last.location.x first.location.x))
(let dy (- last.location.y first.location.y))
(control_actor.set_transform :transformMode "location" :actorName "DAILY_A" :location (list 0 0 300500))
(let moved (control_actor.get_transform :actorName "DAILY_A"))
(let seen (inspect.runtime_report :actorName "DAILY_A"))
(inspect.set_property :actorName "DAILY_S" :propertyName "CharacterMovement.WalkableFloorAngle" :value 60)
(let steepest (inspect.get_property :actorName "DAILY_S" :propertyName "CharacterMovement.WalkableFloorZ").value)
(let whose (manage_networking.get_sessions_info).sessionsInfo.play)
(let kit (nth (system_control.validate_assets :path "/Engine/BasicShapes").results 0))
(control_editor.play :control "stop")
(return (list steps.steps (> (+ (* dx dx) (* dy dy)) 10000) walk.endedBecause moved.location.z (len seen.actors) (contains whose "This Play") (< (abs (- steepest 0.5)) 0.001) kit.kind))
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
            TestEqual(TEXT("three frames, a player who walks, an actor moved in the game, whose Play it is, a part that was told, and a folder that is there"), Read, FString(TEXT("3 1 duration 300500 1 1 1 directory")));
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

bool FMcpDailyRunningGameTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddInfo(TEXT("A Play runs already: nothing to test on."));
        return true;
    }
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    Daily->Start(TEXT(R"(
(let no (try (control_editor.play :control "play" :gameMode "/Script/Engine.Pawn").message "no such mode"))
(let begun (control_editor.play :control "play" :gameMode "/Script/Engine.GameMode"))
(control_editor.start_recording :name "DAILY_one" :durationSeconds 1)
(control_editor.start_recording :control "stop")
(control_editor.start_recording :name "DAILY_two")
(wait 2)
(let end (try (control_editor.start_recording :control "stop").message "It was over already"))
(let usual (inspect.get_stats :statsKind "frame"))
(control_editor.set_game_speed :speed 0.05)
(control_actor.get_transform :readMode "motion" :actorName "PlayerPawn" :durationSeconds 0.05 :intervalSeconds 0.05)
(let slow (inspect.get_stats :statsKind "frame"))
(control_editor.set_game_speed :speed 1)
(inspect.set_property :objectPath "GameMode" :propertyName "DefaultPawnClass" :value "/Script/Engine.SpectatorPawn")
(let info (manage_networking.get_game_framework_info))
(control_editor.play :control "stop")
(return (list end (> slow.frameTimeMs (* usual.frameTimeMs 0.25)) info.gameFrameworkInfo.defaultPawnClass no begun.gameMode))
)"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Until = FPlatformTime::Seconds() + 90.0]() -> bool
    {
        if ((!Daily->IsDone() || McpHandlerUtils::IsPlaySessionRunning()) && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("the script answers"), Daily->IsDone());
        const FString Read = Daily->Finish();
        if (!Daily->bOff)
        {
            TestEqual(TEXT("the second recording ran on, a slow game's frame is as long, the pawn is the one set now, the game mode the one asked for"), Read,
                      FString(TEXT("Recording stopped 1 /Script/Engine.SpectatorPawn no such mode /Script/Engine.GameMode")));
        }
        TArray<FString> Replays;
        const FString Folder = FPaths::ProjectSavedDir() / TEXT("Demos");
        IFileManager::Get().FindFiles(Replays, *(Folder / Daily->Name + TEXT("*")), true, true);
        for (const FString& Replay : Replays)
        {
            IFileManager::Get().Delete(*(Folder / Replay), false, true, true);
        }
        return true;
    }));
    return true;
}

bool FMcpDailyTheirPlayTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddInfo(TEXT("A Play runs already: nothing to test on."));
        return true;
    }
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    Daily->bStops = true;
    Daily->Start(TEXT(R"(
(control_editor.play :control "play")
(wait 12)
(let seen (try (control_actor.get_transform :actorName "PlayerPawn").location 0))
(try (control_actor.set_transform :actorName "PlayerPawn" :location (list 0 0 500)) 0)
(return (list "it went on"))
)"));
    // Ended some frames after its play answered: the script waits by then.
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until = FPlatformTime::Seconds() + 60.0, EndAt = uint64(0)]() mutable -> bool
    {
        if (EndAt == 0 && McpPlaySession::StartedByMcp(McpHandlerUtils::GetPlayWorld()))
        {
            EndAt = GFrameCounter + 20;
        }
        if (GFrameCounter == EndAt)
        {
            GEditor->RequestEndPlayMap();
        }
        return (EndAt != 0 && GFrameCounter > EndAt && !McpHandlerUtils::IsPlaySessionRunning()) || FPlatformTime::Seconds() > Until;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false)); // theirs, as the editor's own button starts it
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Until = FPlatformTime::Seconds() + 90.0]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        const FString Said = Daily->Finish();
        if (!Daily->bOff)
        {
            TestEqual(FString::Printf(TEXT("it reads in their Play, and stops at its first change (%s)"), *Said), Daily->ErrorCode, FString(TEXT("PIE_ACTIVE")));
        }
        TestTrue(TEXT("which goes on"), McpHandlerUtils::IsPlaySessionRunning());
        const TGuardValue<double> Short(McpScript::FrameShare, 0.0);
        Daily->bStops = false;
        Daily->Start(TEXT("(return (list (len (map i (range 3) (control_actor.get_transform :actorName \"PlayerPawn\")))))"));
        TestTrue(TEXT("and has its frame between two reads"), !Daily->IsDone() || Daily->bOff);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Until = FPlatformTime::Seconds() + 120.0]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        const FString Read = Daily->Finish();
        TestTrue(TEXT("all of which are made: ") + Read, Daily->bOff || Read == TEXT("3"));
        GEditor->RequestEndPlayMap();
        return true;
    }));
    // Daily is held until no Play runs: letting go of it takes away what the script made.
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Daily, Until = FPlatformTime::Seconds() + 120.0]() { return !McpHandlerUtils::IsPlaySessionRunning() || FPlatformTime::Seconds() > Until; }));
    return true;
}
#endif
