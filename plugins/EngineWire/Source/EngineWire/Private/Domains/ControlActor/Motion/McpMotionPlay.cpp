#include "Domains/ControlActor/Motion/McpMotionPlay.h"

#include "Containers/Ticker.h"
#include "Domains/ControlActor/Motion/McpMotionRun.h"
#include "Domains/Play/McpPlaySession.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/BridgeHelpers/Responses/McpResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"

namespace
{
TSet<FString> GOwnPlay; // game thread only: the requests whose Play this server started
constexpr double PlayWaitSeconds = 20.0;

// After an entry of the handler: still marked, it refused before its run took the Play over, so nothing else will end it.
void EndUntakenPlay(const FString& RequestId)
{
    if (GOwnPlay.Remove(RequestId) > 0 && GEditor)
    {
        GEditor->RequestEndPlayMap();
    }
}
}

void McpSampleMotionInOwnPlay(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                              TFunction<void()> Run)
{
    McpPlaySession::RequestPlay();
    GOwnPlay.Add(RequestId);
    const double Deadline = FPlatformTime::Seconds() + PlayWaitSeconds;
    TWeakObjectPtr<UEngineWireSubsystem> Weak(Self);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, RequestId, Socket, Deadline, Run](float)
    {
        UWorld* World = McpHandlerUtils::GetPlayWorld();
        const bool bStarted = World && World->HasBegunPlay();
        if (!Weak.IsValid() || (!bStarted && FPlatformTime::Seconds() < Deadline))
        {
            return Weak.IsValid();
        }
        if (!bStarted)
        {
            GOwnPlay.Remove(RequestId);
            // The Play this asked for is withdrawn, so a late start cannot be left running with nobody to end it.
            if (GEditor && GEditor->IsPlaySessionRequestQueued())
            {
                GEditor->CancelRequestPlaySession();
            }
            else if (McpHandlerUtils::IsPlaySessionRunning())
            {
                GEditor->RequestEndPlayMap();
            }
            UEngineWireSubsystem* Bridge = Weak.Get();
            Bridge->RunLatentReply(RequestId, TEXT("control_actor sample_motion"), [Bridge, Socket, RequestId]()
            {
                SendStandardErrorResponse(Bridge, Socket, RequestId, TEXT("PIE_START_TIMEOUT"),
                                          TEXT("startPlay asked for Play In Editor, but no play world began within 20 s."));
            });
            return false;
        }
        McpPlaySession::NoteStarted(World, RequestId, TEXT("a control_actor call with startPlay"));
        // The handler runs again from the core ticker, after its dispatch ended: inside the request's brackets again
        // (principal, change watch, undo block, journal), so its replies are traced as a direct dispatch's are.
        Weak->RunLatentReply(RequestId, TEXT("control_actor sample_motion"), [RequestId, Run]()
        {
            Run();
            EndUntakenPlay(RequestId);
        });
        return false;
    }), 0.0f);
}

bool McpSampleMotionWhenPawnComes(UEngineWireSubsystem* Self, const FString& RequestId, const FString& ActorName,
                                  const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
                                  TFunction<void(const TSharedPtr<FJsonObject>&)> Run)
{
    if (!ActorName.Equals(TEXT("PlayerPawn"), ESearchCase::IgnoreCase) || McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return false;
    }
    double WaitFor = 10.0, MaxReal = 25.0;
    Payload->TryGetNumberField(TEXT("spawnWaitSeconds"), WaitFor);
    Payload->TryGetNumberField(TEXT("maxRealSeconds"), MaxReal);
    MaxReal = FMath::Clamp(MaxReal, 1.0, 50.0);
    WaitFor = FMath::Clamp(WaitFor, 0.1, FMath::Min(30.0, MaxReal));
    const double Start = FPlatformTime::Seconds();
    // Held here while the wait lasts: this entry of the handler ends with no run, and would take the Play with it.
    const bool bOwnPlay = McpMotionTakeOwnPlay(RequestId);
    const FMcpEditorRunHold Hold = BeginEditorRunForMcp();
    const TWeakObjectPtr<UEngineWireSubsystem> Weak(Self);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([=](float)
    {
        const AActor* Pawn = Cast<AActor>(McpHandlerUtils::ResolveRuntimeRole(TEXT("PlayerPawn")));
        const double Waited = FPlatformTime::Seconds() - Start;
        if (!Pawn && Weak.IsValid() && Waited < WaitFor && McpHandlerUtils::IsPlaySessionRunning())
        {
            return true;
        }
        EndEditorRunForMcp(Hold); // given back first: the run holds the window itself
        UEngineWireSubsystem* Bridge = Weak.Get();
        if (!Bridge)
        {
            return false;
        }
        if (bOwnPlay)
        {
            GOwnPlay.Add(RequestId);
        }
        // Named as itself, so an entry that no longer finds it refuses and never waits again.
        const TSharedPtr<FJsonObject> Named = MakeShared<FJsonObject>();
        Named->Values = Payload->Values;
        Named->SetStringField(TEXT("actorName"), Pawn ? McpActorRef(Pawn) : FString());
        Named->SetNumberField(TEXT("maxRealSeconds"), FMath::Max(1.0, MaxReal - Waited));
        const bool bCame = Pawn != nullptr;
        Bridge->RunLatentReply(RequestId, TEXT("control_actor sample_motion"), [=]()
        {
            if (bCame)
            {
                Run(Named);
            }
            else
            {
                SendStandardErrorResponse(Bridge, Socket, RequestId, TEXT("ACTOR_NOT_FOUND"), FString::Printf(
                    TEXT("Actor not found: PlayerPawn (the player had none in %.1f s; a level that opens with a menu gives it one when its button is pressed)."), Waited));
            }
            EndUntakenPlay(RequestId);
        });
        return false;
    }), 0.0f);
    return true;
}

bool McpMotionTakeOwnPlay(const FString& RequestId)
{
    return GOwnPlay.Remove(RequestId) > 0;
}

void McpEndOwnPlayThen(TFunction<void(bool)> Then)
{
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        GEditor->RequestEndPlayMap();
    }
    const double Deadline = FPlatformTime::Seconds() + PlayWaitSeconds;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Deadline, Then](float)
    {
        const bool bEnded = !McpHandlerUtils::IsPlaySessionRunning();
        if (!bEnded && FPlatformTime::Seconds() < Deadline)
        {
            return true;
        }
        Then(bEnded);
        return false;
    }), 0.0f);
}
