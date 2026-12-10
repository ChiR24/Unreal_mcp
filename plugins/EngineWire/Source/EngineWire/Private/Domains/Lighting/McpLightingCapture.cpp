// Copyright (c) 2025 EngineWire Contributors
#include "Domains/Lighting/McpLightingCapture.h"
#include "Domains/Inspect/Look/McpLook.h"

#include "HAL/PlatformTime.h"

namespace McpLightingCapture {
TArray<FLinearColor> Steady(UWorld &World, const FVector &Location, const FRotator &Rotation, float Fov, const FIntPoint &Size, ESceneCaptureSource Source) {
  McpLook::FView View;
  View.Location = Location;
  View.Rotation = Rotation;
  View.Fov = Fov;
  View.Size = Size;
  View.Source = Source == SCS_SceneColorHDR ? McpLook::ESource::Hdr : McpLook::ESource::Ldr;
  bool bBuildCut = false;
  return McpLook::Capture(&World, View, McpLook::DefaultWarmupFrames, FPlatformTime::Seconds() + McpLook::BuildWaitSeconds, bBuildCut);
}
} // namespace McpLightingCapture
