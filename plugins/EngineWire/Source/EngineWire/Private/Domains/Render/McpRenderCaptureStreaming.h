#pragma once

#include "CoreMinimal.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneCaptureComponentCube.h"
#include "ContentStreaming.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTargetCube.h"
#include "RenderingThread.h"

namespace McpRenderHandlers
{
/**
 * The texture streamer chooses each texture's mips from the views it is told about: the editor viewports and the
 * players, never a scene capture. A capture of actors none of those views is near (a hero posed in a studio row for
 * its menu art) drew them at the few mips left resident: painted eyes came out as smears. The capture's own view is
 * given to the streamer (its location, the target's width and its field of view) and the mips it asks for are waited
 * for, up to TimeLimit seconds. Returns the streaming requests still in flight when the wait ended.
 */
inline int32 StreamForCapture(const USceneCaptureComponent2D* Capture2D, const USceneCaptureComponentCube* CaptureCube, float TimeLimit)
{
    IStreamingManager& Streaming = IStreamingManager::Get();
    const bool b2D = Capture2D && Capture2D->TextureTarget;
    if (!b2D && !(CaptureCube && CaptureCube->TextureTarget))
    {
        return 0;
    }
    const USceneCaptureComponent* Capture = b2D ? static_cast<const USceneCaptureComponent*>(Capture2D) : CaptureCube;
    // A cube face is a 90 degree view as wide as the cube target.
    const float Width = b2D ? float(Capture2D->TextureTarget->SizeX) : float(CaptureCube->TextureTarget->SizeX);
    const float Fov = b2D ? Capture2D->FOVAngle : 90.0f;
    const float FovScreenSize = Width / FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(Fov, 1.0f, 170.0f) * 0.5f));
    Streaming.AddViewInformation(Capture->GetComponentLocation(), Width, FovScreenSize);
    FlushRenderingCommands();
    Streaming.UpdateResourceStreaming(0.0f, true);
    return Streaming.BlockTillAllRequestsFinished(TimeLimit);
}
}
