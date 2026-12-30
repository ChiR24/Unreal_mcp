// Copyright (c) 2025 EngineWire Contributors

#include "Core/Requests/McpVisitAssets.h"

#include "Containers/Ticker.h"
#include "Core/Requests/McpLateReply.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"

namespace VisitAssetsParts // named: a unity blob merges files, and anonymous helper names collide
{
constexpr double SecondsInPlay = 0.02; // a running game keeps its frames

struct FVisit
{
    TArray<FSoftObjectPath> Assets;
    TFunction<void(int32, UObject*)> Each;
    TFunction<void(UEngineWireSubsystem&)> Then;
    TSharedPtr<FJsonObject> Changes; // set where Each changes the assets
    const TCHAR* What = nullptr;     // what is counted: a literal
    int32 Next = 0;
    double SaidAt = 0.0;
    bool bCancelled = false;
    bool bGoesOn = true; // false once the request is answered; kept here, for RunLatentReply may run a turn on a later tick

    // At least one asset, then more until Seconds are over; true once none is left.
    bool Turn(double Seconds)
    {
        const double Until = FPlatformTime::Seconds() + Seconds;
        while (Next < Assets.Num())
        {
            const int32 Index = Next++;
            Each(Index, Assets[Index].TryLoad());
            if (FPlatformTime::Seconds() >= Until)
            {
                break;
            }
        }
        return Next >= Assets.Num();
    }

    // As its turn ends with some left: the reply comes in a later turn, which knows only its own changes.
    void Keep(const FString& RequestId) const
    {
        if (Changes)
        {
            McpKeepForLaterReply(RequestId, Changes);
        }
    }
};

// One frame's turn. False once the request is answered.
bool GoOn(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, FVisit& Visit)
{
    // An editor in the background draws three frames a second and sleeps in between: that time is taken. A change of an asset
    // (a mesh built and saved) takes a second or more, and is not to wait for a frame each time.
    const double Seconds = McpHandlerUtils::IsPlaySessionRunning() ? SecondsInPlay : Visit.Changes ? 1.0 : FApp::HasFocus() ? 0.1 : 0.25;
    const bool bDone = !Visit.bCancelled && Visit.Turn(Seconds);
    if (Visit.bCancelled || (bDone && !Bridge.CommitAutomationRequest(RequestId)))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("Cancelled after %d of %d %s; %s."), Visit.Next, Visit.Assets.Num(),
            Visit.What, Visit.Changes ? TEXT("what was done to those stays") : TEXT("nothing was changed")), Visit.Changes, TEXT("CANCELLED"));
        return false;
    }
    if (bDone)
    {
        Visit.Then(Bridge);
        return false;
    }
    Visit.Keep(RequestId);
    if (FPlatformTime::Seconds() - Visit.SaidAt >= 1.0)
    {
        Visit.SaidAt = FPlatformTime::Seconds();
        Bridge.SendProgressUpdate(RequestId, 100.0f * Visit.Next / Visit.Assets.Num(),
                                  FString::Printf(TEXT("%d of %d %s"), Visit.Next, Visit.Assets.Num(), Visit.What));
    }
    return true;
}
} // namespace VisitAssetsParts

void McpVisitAssets(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Action,
                    TSharedPtr<FMcpBridgeWebSocket> Socket, TArray<FSoftObjectPath> Assets,
                    TFunction<void(int32, UObject*)> Each, TFunction<void(UEngineWireSubsystem&)> Then, double FirstSeconds,
                    TSharedPtr<FJsonObject> Changes, const TCHAR* What)
{
    using namespace VisitAssetsParts;
    const TSharedRef<FVisit> Visit = MakeShared<FVisit>();
    Visit->Assets = MoveTemp(Assets);
    Visit->Each = MoveTemp(Each);
    Visit->Then = MoveTemp(Then);
    Visit->Changes = MoveTemp(Changes);
    Visit->What = What;
    if (Visit->Turn(FMcpResponseCaptureRegistry::Get().IsBatchStep(RequestId) ? TNumericLimits<double>::Max()
                    : McpHandlerUtils::IsPlaySessionRunning()                 ? SecondsInPlay : FirstSeconds))
    {
        Visit->Then(Bridge);
        return;
    }
    Visit->Keep(RequestId);
    Bridge.RegisterAutomationRequestCancellation(RequestId, [Weak = TWeakPtr<FVisit>(Visit)]() {
        if (const TSharedPtr<FVisit> Live = Weak.Pin())
        {
            Live->bCancelled = true;
        }
    });
    const TWeakObjectPtr<UEngineWireSubsystem> Owner(&Bridge);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Owner, RequestId, Action, Socket, Visit](float) {
        UEngineWireSubsystem* Self = Owner.Get();
        if (!Self || !Visit->bGoesOn)
        {
            return false;
        }
        // No asset is changed while a game plays: the user may have pressed Play since the last turn. It goes on after.
        const bool bWaits = Visit->Changes && !Visit->bCancelled && McpHandlerUtils::IsPlaySessionRunning();
        if (!bWaits && !Self->IsProcessingAutomationRequest()) // an engine wait inside another call ticked this: the next frame then
        {
            // In the request's own brackets each time: what a load logs comes back with the reply.
            Self->RunLatentReply(RequestId, Action, [Self, RequestId, Socket, Visit]() { Visit->bGoesOn = Visit->bGoesOn && GoOn(*Self, RequestId, Socket, *Visit); });
        }
        return Visit->bGoesOn;
    }));
}
