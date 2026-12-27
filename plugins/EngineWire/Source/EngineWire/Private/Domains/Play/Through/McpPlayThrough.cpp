#include "Domains/Play/Through/McpPlayThrough.h"

#include "Containers/Ticker.h"
#include "Domains/Play/McpPlaySession.h"
#include "Domains/Play/Through/McpPlayThroughRun.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/DateTime.h"

namespace McpPlayThrough
{
namespace ThroughParts
{
bool GRunning = false; // one at a time: a second would press the same player's keys
} // namespace ThroughParts

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    using namespace ThroughParts;
    const auto Refuse = [&](const TCHAR* Code, const FString& Message)
    {
        Bridge.SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    };
    UWorld* World = McpHandlerUtils::GetPlayWorld();
    if (!World || !McpPlaySession::StartedByMcp(World))
    {
        return Refuse(TEXT("PLAY_NOT_STARTED_BY_MCP"), TEXT("play_through presses the player's keys in a Play session started through this "
                      "server (control_editor play); none runs, or the running one may be someone's game."));
    }
    if (GRunning)
    {
        return Refuse(TEXT("PLAY_THROUGH_RUNNING"), TEXT("A play_through call is still running: wait for its reply."));
    }
    const TSharedRef<FRun> Run = MakeShared<FRun>();
    const FString BadKeys = TakeKeys(Payload, Run->Keys);
    if (!BadKeys.IsEmpty())
    {
        return Refuse(TEXT("INVALID_ARGUMENT"), BadKeys);
    }
    Run->Seconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("seconds"), 120.0), 1.0, 1800.0);
    Run->Progress.StuckSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("stuckSeconds"), 10.0), 1.0, 120.0);
    Run->GiveUp = FMath::Clamp(GetJsonNumberField(Payload, TEXT("giveUpSeconds"), 40.0), Run->Progress.StuckSeconds, 600.0);
    Run->Progress.GroundCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("groundCm"), 200.0), 20.0, 5000.0);
    Run->NoPicture = GetJsonBoolField(Payload, TEXT("pictures"), true) ? TEXT("") : TEXT("-");
    Run->PictureName = TEXT("play_through_") + FDateTime::Now().ToString(TEXT("%m%d_%H%M%S"));
    Run->StartReal = Run->LastReal = FPlatformTime::Seconds();
    Run->World = World; // the first tick may already be in another map
    Run->Session = World->GetGameInstance();
    if (const auto* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal()) Run->Caller = *Caller;
    Run->Hold = BeginEditorRunForMcp(Run->NoPicture.IsEmpty());
    const double Fps = GetJsonNumberField(Payload, TEXT("fps"), 0.0);
    if (Fps > 0.0)
    {
        HoldFixedStepForMcp(Run->Hold, Fps);
    }
    GRunning = true;
    Run->bCancelled = !Bridge.RegisterAutomationRequestCancellation(RequestId, [Weak = TWeakPtr<FRun>(Run)]
    {
        if (const TSharedPtr<FRun> Live = Weak.Pin())
        {
            Live->bCancelled = true;
        }
    });
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Owner = TWeakObjectPtr<UEngineWireSubsystem>(&Bridge), Run, RequestId, Socket](float)
    {
        UEngineWireSubsystem* Self = Owner.Get();
        const McpCapabilityPrincipal::FActiveRequestScope Scope(Run->Caller.IsSet() ? &Run->Caller.GetValue() : nullptr);
        if (Self && Self->IsAutomationRequestCancellationClaimed(RequestId)) Run->bCancelled = true;
        const FString Ended = Self ? Step(*Run) : FString(TEXT("play_ended"));
        if (Ended.IsEmpty())
        {
            if (Run->LastReal - Run->SaidAt >= 5.0)
            {
                Run->SaidAt = Run->LastReal;
                Self->SendProgressUpdate(RequestId, static_cast<float>(100.0 * Run->Clock / Run->Seconds),
                    FString::Printf(TEXT("%.0f of %.0f s played, at %.0f, %.0f, %.0f; %d stop(s)"), Run->Clock, Run->Seconds, Run->Where.X, Run->Where.Y, Run->Where.Z, Run->Progress.Stops.Num()));
            }
            return true;
        }
        LetGo(*Run);
        GRunning = false;
        if (!Self)
        {
            EndEditorRunForMcp(Run->Hold);
            return false;
        }
        Self->RunLatentReply(RequestId, TEXT("control_editor play_through"), [Self, Run, RequestId, Socket, Ended]
        {
            FString Message;
            TArray<FString> Warnings;
            const McpCapabilityPrincipal::FActiveRequestScope ReplyScope(Run->Caller.IsSet() ? &Run->Caller.GetValue() : nullptr);
            const bool bCancelled = !Self->CommitAutomationRequest(RequestId) || Run->bCancelled;
            if (bCancelled) Self->ClearAutomationRequestCancellation(RequestId);
            const TSharedPtr<FJsonObject> Data = Tell(*Run, bCancelled ? FString(TEXT("cancelled")) : Ended, Message, Warnings);
            EndEditorRunForMcp(Run->Hold); // after the last picture
            if (bCancelled)
            {
                Self->SendAutomationResponse(Socket, RequestId, false, TEXT("Cancelled after ") + Message, Data, TEXT("CANCELLED"));
                return;
            }
            SendStandardSuccessResponse(Self, Socket, RequestId, Message, Data, Warnings);
        });
        return false;
    }), 0.0f);
    return true;
}
} // namespace McpPlayThrough
