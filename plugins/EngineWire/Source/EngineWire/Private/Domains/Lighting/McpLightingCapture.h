// Copyright (c) 2025 EngineWire Contributors
// A scene capture that renders as the level's own view does. A scene capture keeps no view state unless asked, and
// without one it has no eye adaptation (the exposure volume is ignored: the frame is drawn at an exposure of 1) and no
// history for temporal effects such as volumetric fog. This one keeps its state and renders until two frames in a row
// agree (their mean brightness within 0.5%, at most 16 frames) with nothing left building (shaders, meshes, textures:
// McpLook::FinishBuilding): eye adaptation moves at its own speed, so a fixed number
// of frames would not say it has settled. The last frame is returned; empty when the target has no resource.
#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"

class UWorld;

namespace McpLightingCapture {
ENGINEWIRE_API TArray<FLinearColor> Steady(UWorld &World, const FVector &Location, const FRotator &Rotation, float Fov, const FIntPoint &Size, ESceneCaptureSource Source);
}
