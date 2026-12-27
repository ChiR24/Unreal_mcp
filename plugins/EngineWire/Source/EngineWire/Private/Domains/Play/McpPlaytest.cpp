#include "Domains/Play/McpPlaytest.h"

#include "AIController.h"
#include "Blueprint/AIBlueprintHelperLibrary.h"
#include "Domains/Debug/Contracts/McpContracts.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Log/McpLogHistory.h"
#include "Domains/Navigation/McpNavPath.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h" // EPathFollowingRequestResult: AIController.h only declares it from 5.x on

namespace McpPlaytest
{
namespace PlaytestParts
{
bool GRunning = false; // one leg at a time: two would steer the same game

bool ReadGoal(const TSharedPtr<FJsonObject>& Payload, UWorld* World, FVector& Out, FString& OutError)
{
    FString Name;
    if (Payload->TryGetStringField(TEXT("goalActor"), Name) && !Name.IsEmpty())
    {
        const AActor* Actor = FindActorByNameInWorldForMcp(World, Name, false);
        Out = Actor ? Actor->GetActorLocation() : FVector::ZeroVector;
        OutError = Actor ? FString() : FString::Printf(TEXT("goalActor '%s' names no actor in the running game."), *Name);
        return Actor != nullptr;
    }
    OutError = TEXT("Give goal (a point) or goalActor.");
    Out = ExtractVectorField(Payload, TEXT("goal"), FVector::ZeroVector);
    return Payload->HasField(TEXT("goal"));
}

// How long a leg waits for the game's nav mesh to hold still: its own build at Play start, or the rebuild after a door
// opened, takes a second or two. The nav system builds its tiles a slice per frame, so in a game running under 1 fps
// (unrendered, off screen or on a software renderer) a few tiles can take minutes: past the wait, the build still
// running is finished in place. Changed areas still queued after the whole wait are the game changing the mesh every
// frame (something moving that the nav mesh is built round), not one change to wait for, so the leg walks the mesh as
// it stands; only tiles that will not finish refuse it.
constexpr double NavWaitSeconds = 10.0;

// Ends a leg that never started driving.
void Drop(UEngineWireSubsystem& Bridge, FRun& Run, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket,
          const TCHAR* Code, const FString& Message)
{
    EndEditorRunForMcp(Run.Hold);
    GRunning = false;
    Bridge.SendAutomationError(Socket, RequestId, Message, Code);
}

// Whether the game's nav mesh is still building under the leg's way: a leg asked for then waits for it.
bool NavStillBuilding(const FRun& Run)
{
    UWorld* World = Run.World.Get();
    const APawn* Pawn = Run.Pawn.Get();
    if (!World || !Pawn || !Run.Controller.IsValid())
    {
        return false;
    }
    McpNavigationHandlers::FMcpNavPath Path;
    FString Code;
    FString Error;
    return !McpNavigationHandlers::FindNavPath(World, Pawn->GetActorLocation(), Run.Goal, McpNavigationHandlers::McpNavPathExtent, Path, Code, Error)
        && Code == TEXT("NAV_BUILD_IN_PROGRESS");
}

// Starts the leg: false while the nav mesh is still building and it can wait longer, else true once it replied or set
// the pawn walking (ticked to its verdict).
bool TryBegin(UEngineWireSubsystem& Bridge, const TSharedPtr<FRun>& Run, const FString& RequestId,
              const TSharedPtr<FMcpBridgeWebSocket>& Socket, bool bLastTry)
{
    UWorld* World = Run->World.Get();
    APawn* Pawn = Run->Pawn.Get();
    AController* Controller = Run->Controller.Get();
    if (!World || !Pawn || !Controller)
    {
        Drop(Bridge, *Run, RequestId, Socket, World ? TEXT("NO_PAWN") : TEXT("PIE_NOT_RUNNING"),
             World ? McpPlaySession::NoPawnMessage : FString(TEXT("Play stopped before the leg began.")));
        return true;
    }
    Run->Start = Run->Last = Pawn->GetActorLocation();
    // The way first: with no full path on the nav mesh the leg is not tried, and that is no verdict on the game.
    McpNavigationHandlers::FMcpNavPath Path;
    FString Code;
    FString Error;
    bool bFound = McpNavigationHandlers::FindNavPath(World, Run->Start, Run->Goal, McpNavigationHandlers::McpNavPathExtent, Path, Code, Error);
    if (!bFound && Code == TEXT("NAV_BUILD_IN_PROGRESS"))
    {
        if (!bLastTry)
        {
            return false;
        }
        UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
        if (ANavigationData* Data = Nav ? Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate) : nullptr)
        {
            Data->EnsureBuildCompletion();
            Code.Reset();
            Error.Reset();
            bFound = McpNavigationHandlers::FindNavPath(World, Run->Start, Run->Goal, McpNavigationHandlers::McpNavPathExtent, Path, Code, Error, true);
        }
    }
    if (!bFound)
    {
        Drop(Bridge, *Run, RequestId, Socket, *Code, Error);
        return true;
    }
    if (Path.Reason != TEXT("ok"))
    {
        EndEditorRunForMcp(Run->Hold);
        GRunning = false;
        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("verdict"), TEXT("inconclusive"));
        Result->SetStringField(TEXT("ended"), Path.Reason);
        Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Inconclusive: the nav mesh gives no full path to the "
                                      "goal (%s), so the leg was not tried."), *Path.Reason), Result);
        return true;
    }
    Run->BestDistance = FVector::Dist2D(Run->Start, Run->Goal);
    Run->Route = Path.Points;
    Run->Route.Insert(Run->Start, 0);
    Run->BestLeft = TNumericLimits<double>::Max();
    Run->StartGame = World->GetTimeSeconds();
    Run->StartReal = FPlatformTime::Seconds();
    Run->LogSince = FMcpLogHistory::Now();
    if (APlayerController* Player = Cast<APlayerController>(Controller))
    {
        UAIBlueprintHelperLibrary::SimpleMoveToLocation(Player, Run->Goal);
    }
    else if (AAIController* AI = Cast<AAIController>(Controller))
    {
        // A move refused outright read as "stuck" two seconds later, though nothing had been driven. The move stops within
        // half the leg's radius of the goal itself: stopping on overlap adds the capsule's radius, so a pawn told to stop at
        // 20 cm halted 54 cm off and a 40 cm leg read as stuck.
        if (AI->MoveToLocation(Run->Goal, static_cast<float>(Run->AcceptRadius * 0.5), false) == EPathFollowingRequestResult::Failed)
        {
            Drop(Bridge, *Run, RequestId, Socket, TEXT("MOVE_FAILED"), TEXT("The pawn's AI controller refused the move (its path "
                 "following could not start), so nothing was driven."));
            return true;
        }
    }
    TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Bridge);
    // Checks that judge a look are judged in a frame that captured the sky they are lit by, once the game has stepped:
    // asked of every frame of the leg, as it may end in any, and the leg's end waits a frame when its frame missed it.
    const bool bLooks = McpContracts::JudgesLook(Run->Checks);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakBridge, Run, RequestId, Socket, bLooks, Held = FString()](float) mutable -> bool {
        const FString Ended = Held.IsEmpty() ? Advance(*Run) : Held;
        if (Ended.IsEmpty() && WeakBridge.IsValid())
        {
            if (bLooks)
            {
                McpLook::RequestFrameSky();
            }
            return true;
        }
        if (bLooks && !Ended.IsEmpty() && WeakBridge.IsValid() && !McpLook::LookFrameReady())
        {
            Held = Ended;
            return true;
        }
        if (AController* Driver = Run->Controller.Get())
        {
            Driver->StopMovement();
        }
        EndEditorRunForMcp(Run->Hold);
        GRunning = false;
        if (UEngineWireSubsystem* Self = WeakBridge.Get())
        {
            // The leg ends on a later tick, after the dispatch: judged and answered inside the request's brackets again
            // (principal, change watch, undo block, journal), which a reply sent straight from the ticker would skip.
            Self->RunLatentReply(RequestId, TEXT("control_editor playtest"), [Self, Run, RequestId, Socket, Ended]() {
                FString Verdict;
                FString Message;
                const TSharedPtr<FJsonObject> Result = Judge(*Run, Ended.IsEmpty() ? FString(TEXT("world_ended")) : Ended, Verdict, Message);
                Self->SendAutomationResponse(Socket, RequestId, true, Message, Result);
            });
        }
        return false;
    }), 0.0f);
    return true;
}

// Begins the leg once the game's nav mesh holds still, or at GiveUp, whatever it does then.
void WaitForNav(UEngineWireSubsystem& Bridge, const TSharedPtr<FRun>& Run, const FString& RequestId,
                const TSharedPtr<FMcpBridgeWebSocket>& Socket, double GiveUp)
{
    TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Bridge);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakBridge, Run, RequestId, Socket, GiveUp](float) -> bool {
        UEngineWireSubsystem* Self = WeakBridge.Get();
        if (!Self)
        {
            EndEditorRunForMcp(Run->Hold);
            GRunning = false;
            return false;
        }
        if (FPlatformTime::Seconds() < GiveUp && NavStillBuilding(*Run))
        {
            return true;
        }
        // Begun (or refused) from the core ticker, after the dispatch ended: inside the request's brackets again
        // (principal, change watch, undo block, journal), which a reply sent straight from here would skip. That can be a
        // tick later, when the nav mesh may be building again: before GiveUp the leg then waits on.
        Self->RunLatentReply(RequestId, TEXT("control_editor playtest"), [Self, Run, RequestId, Socket, GiveUp]() {
            if (!TryBegin(*Self, Run, RequestId, Socket, FPlatformTime::Seconds() >= GiveUp))
            {
                WaitForNav(*Self, Run, RequestId, Socket, GiveUp);
            }
        });
        return false;
    }), 0.1f);
}
} // namespace PlaytestParts

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    using namespace PlaytestParts;
    auto Refuse = [&](const TCHAR* Code, const FString& Message)
    {
        Bridge.SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    };
    if (!GEditor)
    {
        return Refuse(TEXT("EDITOR_NOT_AVAILABLE"), TEXT("The editor is not available (a commandlet or a shutting-down editor)."));
    }
    UWorld* World = McpHandlerUtils::GetPlayWorld();
    if (!World)
    {
        return Refuse(TEXT("PIE_NOT_RUNNING"), TEXT("No game is running: start one with control_editor play, then run the leg."));
    }
    if (GRunning)
    {
        return Refuse(TEXT("PLAYTEST_RUNNING"), TEXT("A playtest leg is already running: wait for its reply."));
    }
    if (!McpPlaySession::StartedByMcp(World))
    {
        return Refuse(TEXT("PLAY_NOT_STARTED_BY_MCP"), TEXT("The running game was started in the editor, not through this server: someone "
                      "may be playing it, so nothing is driven. Start one of your own (control_editor play) once it has ended."));
    }
    // A leg in a paused world sat out its whole time limit and came back inconclusive, with nothing having moved.
    if (World->IsPaused())
    {
        return Refuse(TEXT("GAME_PAUSED"), TEXT("The running game is paused (its own pause menu or title screen, or control_editor "
                      "pause), so nothing would move: resume it (control_editor play with control resume and unpauseGame true), then run the leg."));
    }
    TSharedPtr<FRun> Run = MakeShared<FRun>();
    APawn* Pawn = McpPlaySession::ResolvePawn(World, GetJsonStringField(Payload, TEXT("actorName")));
    AController* Controller = Pawn ? Pawn->GetController() : nullptr;
    FString Error;
    if (!Controller)
    {
        return Refuse(TEXT("NO_PAWN"), McpPlaySession::NoPawnMessage);
    }
    if (!ReadGoal(Payload, World, Run->Goal, Error) || !McpPlaySession::ParseAssertions(Payload, TEXT("checks"), Run->Checks, Run->CheckTexts, Error))
    {
        return Refuse(TEXT("INVALID_ARGUMENT"), Error);
    }
    Run->World = World;
    Run->Pawn = Pawn;
    Run->Controller = Controller;
    Run->AcceptRadius = FMath::Clamp(GetJsonNumberField(Payload, TEXT("acceptRadius"), 100.0), 10.0, 2000.0);
    Run->StuckSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("stuckSeconds"), 2.0), 0.5, 20.0);
    Run->FallCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("fallCm"), 500.0), 50.0, 100000.0);
    Run->MaxGameSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxSeconds"), 15.0), 1.0, 60.0);
    // A minimized editor, left to itself, runs Play at about 3 fps: held at speed for the leg, as sample_motion does.
    Run->Hold = BeginEditorRunForMcp();
    GRunning = true;
    if (TryBegin(Bridge, Run, RequestId, Socket, false))
    {
        return true;
    }
    // A leg asked for while the game's nav mesh builds waited for it, rather than refusing a caller who then has to poll.
    WaitForNav(Bridge, Run, RequestId, Socket, FPlatformTime::Seconds() + NavWaitSeconds);
    return true;
}
} // namespace McpPlaytest
