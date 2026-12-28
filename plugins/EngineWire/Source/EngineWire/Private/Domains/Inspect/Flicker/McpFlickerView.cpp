// McpFlickerView.cpp: the picture find_flicker looks at, and how it is held meanwhile (McpFlickerView.h).
#include "Domains/Inspect/Flicker/McpFlickerView.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/SkinnedMeshComponent.h"
#include "Domains/Inspect/McpInspectShared.h"
#include "Domains/Inspect/View/McpInspectViewIds.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "UObject/UObjectIterator.h"

namespace McpFlicker
{
static FText Why() { return NSLOCTEXT("EngineWire", "McpFlicker", "EngineWire looks for flicker"); }

FAsPlayed::FAsPlayed(const FPicture& In)
    : Of(In), bMoveable(In.World->bIsCameraMoveableWhenPaused), bEditorView(In.Editor && !In.Editor->IsInGameView()), LastStep(In.World->DeltaTimeSeconds),
      LastRealStep(In.World->DeltaRealTimeSeconds), LastFrame(FApp::GetDeltaTime())
{
    Of.World->bIsCameraMoveableWhenPaused = true;
    Of.World->DeltaTimeSeconds = 0.0f; // materials that move what they draw take its speed from it
    Of.World->DeltaRealTimeSeconds = 1.0f / 60.0f;
    FApp::SetDeltaTime(1.0 / 60.0);
    for (TObjectIterator<USkinnedMeshComponent> It; It; ++It)
    {
        if (It->GetWorld() == Of.World)
        {
            It->ClearMotionVector();
        }
    }
    if (bEditorView)
    {
        Of.Editor->SetGameView(true);
    }
    if (Of.Editor)
    {
        Of.Editor->AddRealtimeOverride(true, Why());
        Eye.Location = Of.Editor->GetViewLocation();
    }
    const APlayerController* Player = Of.Game ? Of.World->GetFirstPlayerController() : nullptr;
    Manager = Player ? Player->PlayerCameraManager : nullptr;
    if (Manager)
    {
        Eye = Manager->GetCameraCacheView();
    }
}

FAsPlayed::~FAsPlayed()
{
    Put(FVector::ZeroVector);
    Of.World->bIsCameraMoveableWhenPaused = bMoveable;
    Of.World->DeltaTimeSeconds = LastStep;
    Of.World->DeltaRealTimeSeconds = LastRealStep;
    FApp::SetDeltaTime(LastFrame);
    if (Of.Editor)
    {
        Of.Editor->RemoveRealtimeOverride(Why(), false);
    }
    if (bEditorView)
    {
        Of.Editor->SetGameView(false);
    }
    if (Of.Editor)
    {
        Of.Editor->Invalidate();
    }
}

void FAsPlayed::Sway()
{
    const double Angle = 2.4 * ++Step;
    Put(FVector(FMath::Cos(Angle), FMath::Sin(Angle), FMath::Sin(2.0 * Angle)) * 0.01);
    // As the engine does at the start of each frame of its own: where a part was in the last one is where it is now.
    ENQUEUE_RENDER_COMMAND(McpNothingMoved)([Scene = Of.World->Scene](FRHICommandListImmediate&) { Scene->StartFrame(); });
}

void FAsPlayed::Put(const FVector& Aside)
{
    FMinimalViewInfo View = Eye;
    View.Location += Aside;
    if (Manager)
    {
        Manager->SetCameraCachePOV(View);
    }
    else if (Of.Editor)
    {
        Of.Editor->SetViewLocation(View.Location);
    }
}

bool Take(const TSharedPtr<FJsonObject>& Payload, FPicture& Out, FString& OutError, FString& OutCode)
{
    if (!McpHandlerUtils::IsPlaySessionRunning() || GEditor->bIsSimulatingInEditor)
    {
        McpInspectHandlers::FMcpViewCapture View;
        if (!McpInspectHandlers::McpCaptureView(Payload, TEXT("find_flicker"), true, View, OutError, OutCode))
        {
            return false;
        }
        Out = {View.Client->GetWorld(), View.Client->Viewport, nullptr, View.Client};
        return true;
    }
    for (const TCHAR* Field : {TEXT("location"), TEXT("rotation"), TEXT("fov"), TEXT("camera")})
    {
        if (Payload->HasField(Field))
        {
            OutError = FString::Printf(TEXT("While the game runs, its own picture is looked at, as the player sees it: %s places the level viewport's camera, which is looked through when no game runs."), Field);
            OutCode = TEXT("INVALID_ARGUMENT");
            return false;
        }
    }
    Out.World = McpHandlerUtils::GetPlayWorld();
    Out.Game = Out.World ? Out.World->GetGameViewport() : nullptr;
    Out.Viewport = Out.Game ? Out.Game->Viewport : nullptr;
    const bool bDrawn = FApp::CanEverRender() && Out.Viewport && Out.Viewport->GetSizeXY().GetMin() > 0 && Out.World->GetFirstLocalPlayerFromController();
    OutError = !Out.World ? McpHandlerUtils::WithheldEditorMessage : FApp::CanEverRender()
        ? TEXT("The game has no picture yet: its window has no size, or no player looks into it.") : TEXT("This editor does not render (it was started with -nullrhi).");
    OutCode = !Out.World ? McpAuthorizationCodes::PathNotPermitted : FApp::CanEverRender() ? TEXT("VIEWPORT_NOT_READY") : TEXT("NO_RENDERER");
    return bDrawn;
}
} // namespace McpFlicker
