// Copyright (c) 2025 EngineWire Contributors
// A frame of the view drawn as the player's own screen draws it, for the lighting tools to measure: the look's capture
// (McpLook::Capture), which keeps its view state (eye adaptation, temporal history, volumetric fog), sizes the scene
// textures to the frame, holds the world's clock, captures the real-time sky light whole, waits for what the scene
// still builds, and writes the final colour as the screen gets it (sRGB of the light). A capture of its own lacked
// those, and a 256x144 frame read about half a stop darker than the same view on screen. Source is SCS_FinalColorLDR
// (the final colour) or SCS_SceneColorHDR (the scene's light before the tone mapper); empty when nothing renders.
#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"

class UWorld;

namespace McpLightingCapture {
ENGINEWIRE_API TArray<FLinearColor> Steady(UWorld &World, const FVector &Location, const FRotator &Rotation, float Fov, const FIntPoint &Size, ESceneCaptureSource Source);
}
