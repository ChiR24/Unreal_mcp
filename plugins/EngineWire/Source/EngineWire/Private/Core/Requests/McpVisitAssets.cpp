// Copyright (c) 2025 EngineWire Contributors

#include "Core/Requests/McpVisitAssets.h"

#include "Containers/Ticker.h"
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
};

// One frame's turn. False once the request is answered.
bool GoOn(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, FVisit& Visit)
{
    // An editor in the background draws three frames a second and sleeps in between: that time is taken.
    const bool bDone = !Visit.bCancelled && Visit.Turn(McpHandlerUtils::IsPlaySessionRunning() ? SecondsInPlay : FApp::HasFocus() ? 0.1 : 0.25);
    if (Visit.bCancelled || (bDone && !Bridge.CommitAutomationRequest(RequestId)))
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Cancelled after %d of %d assets; nothing was changed."),
                                                                      Visit.Next, Visit.Assets.Num()), TEXT("CANCELLED"));
        return false;
    }
    if (bDone)
    {
        Visit.Then(Bridge);
        return false;
    }
    if (FPlatformTime::Seconds() - Visit.SaidAt >= 1.0)
    {
        Visit.SaidAt = FPlatformTime::Seconds();
        Bridge.SendProgressUpdate(RequestId, 100.0f * Visit.Next / Visit.Assets.Num(),
                                  FString::Printf(TEXT("%d of %d assets read"), Visit.Next, Visit.Assets.Num()));
    }
    return true;
}
} // namespace VisitAssetsParts

void McpVisitAssets(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Action,
                    TSharedPtr<FMcpBridgeWebSocket> Socket, TArray<FSoftObjectPath> Assets,
                    TFunction<void(int32, UObject*)> Each, TFunction<void(UEngineWireSubsystem&)> Then, double FirstSeconds)
{
    using namespace VisitAssetsParts;
    const TSharedRef<FVisit> Visit = MakeShared<FVisit>();
    Visit->Assets = MoveTemp(Assets);
    Visit->Each = MoveTemp(Each);
    Visit->Then = MoveTemp(Then);
    if (Visit->Turn(FMcpResponseCaptureRegistry::Get().IsBatchStep(RequestId) ? TNumericLimits<double>::Max()
                    : McpHandlerUtils::IsPlaySessionRunning()                 ? SecondsInPlay : FirstSeconds))
    {
        Visit->Then(Bridge);
        return;
    }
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
        if (!Self->IsProcessingAutomationRequest()) // an engine wait inside another call ticked this: the next frame then
        {
            // In the request's own brackets each time: what a load logs comes back with the reply.
            Self->RunLatentReply(RequestId, Action, [Self, RequestId, Socket, Visit]() { Visit->bGoesOn = Visit->bGoesOn && GoOn(*Self, RequestId, Socket, *Visit); });
        }
        return Visit->bGoesOn;
    }));
}
