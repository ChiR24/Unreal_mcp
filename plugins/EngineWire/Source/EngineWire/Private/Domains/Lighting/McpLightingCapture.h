// Copyright (c) 2025 EngineWire Contributors
// A scene capture that renders as the level's own view does. A scene capture keeps no view state unless asked, and
// without one it has no eye adaptation (the exposure volume is ignored: the frame is drawn at an exposure of 1) and no
// history for temporal effects such as volumetric fog. This one keeps its state and renders twice, returning the
// second frame, so exposure and volumetric fog are what a camera there would see.
#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"

class UWorld;

namespace McpLightingCapture {
ENGINEWIRE_API TArray<FLinearColor> Steady(UWorld &World, const FVector &Location, const FRotator &Rotation, float Fov, const FIntPoint &Size, ESceneCaptureSource Source);
}
