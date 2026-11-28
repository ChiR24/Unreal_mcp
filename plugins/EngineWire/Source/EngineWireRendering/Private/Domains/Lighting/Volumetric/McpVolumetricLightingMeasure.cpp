// Copyright (c) 2025 EngineWire Contributors
// What the view shows. Its surface points come back from its depth (the scene depth is the distance along the view
// axis, so a pixel's point is the eye plus its ray scaled to that depth). The key's shafts are what it scatters in the
// air: the view rendered in scene-linear HDR with the key's volumetric scattering and without, both through a steady
// capture so the volumetric fog has its history; the share is the difference of their mean luminance over the first.
#include "Domains/Lighting/Volumetric/McpVolumetricLighting.h"
#include "Domains/Inspect/View/McpInspectViewIds.h"
#include "Domains/Lighting/McpLightingCapture.h"

#include "Components/LightComponent.h"
#include "Engine/Light.h"
#include "Engine/World.h"

namespace McpVolumetricLighting {
namespace {
constexpr float FarDepth = 1.0e7f; // scene depth past this (cm) is the sky
const FIntPoint MeasureSize(256, 144);

double MeanLuminance(const TArray<FLinearColor> &Pixels) {
  double Sum = 0;
  for (const FLinearColor &P : Pixels) {
    Sum += 0.2126 * P.R + 0.7152 * P.G + 0.0722 * P.B;
  }
  return Pixels.Num() ? Sum / Pixels.Num() : 0;
}
} // namespace

FPoints SurfacePoints(UWorld &World, const FVector &At, const FRotator &Turn, float Fov, const FIntPoint &Size) {
  FPoints Out;
  const TArray<FLinearColor> Depth = McpInspectHandlers::McpCapturePass(&World, At, Turn, Fov, Size, SCS_SceneDepth);
  Out.Pixels = Depth.Num();
  if (Depth.Num() != Size.X * Size.Y) {
    return Out;
  }
  const FRotationMatrix Axes(Turn);
  const FVector Forward = Axes.GetUnitAxis(EAxis::X), Right = Axes.GetUnitAxis(EAxis::Y), Up = Axes.GetUnitAxis(EAxis::Z);
  const double Half = FMath::Tan(FMath::DegreesToRadians(Fov / 2.0)), Aspect = double(Size.Y) / Size.X;
  for (int32 Y = 0; Y < Size.Y; ++Y) {
    for (int32 X = 0; X < Size.X; ++X) {
      const float D = Depth[Y * Size.X + X].R;
      if (D <= 0 || D >= FarDepth) {
        continue;
      }
      const double U = (X + 0.5) / Size.X * 2.0 - 1.0, V = (Y + 0.5) / Size.Y * 2.0 - 1.0;
      Out.At.Add(At + (Forward + Right * (U * Half) - Up * (V * Half * Aspect)) * D);
    }
  }
  return Out;
}

double ShaftShare(UWorld &World, ALight &Key, const FVector &At, const FRotator &Turn, float Fov) {
  if (!Key.GetLightComponent()) {
    return 0.0; // a light actor whose component was removed casts no shafts
  }
  ULightComponent &C = *Key.GetLightComponent();
  const float Was = C.VolumetricScatteringIntensity;
  World.SendAllEndOfFrameUpdates();
  const double With = MeanLuminance(McpLightingCapture::Steady(World, At, Turn, Fov, MeasureSize, SCS_SceneColorHDR));
  C.SetVolumetricScatteringIntensity(0.f);
  World.SendAllEndOfFrameUpdates();
  const double Without = MeanLuminance(McpLightingCapture::Steady(World, At, Turn, Fov, MeasureSize, SCS_SceneColorHDR));
  C.SetVolumetricScatteringIntensity(Was);
  World.SendAllEndOfFrameUpdates();
  return With > 0 ? FMath::Max(With - Without, 0.0) / With : 0;
}
} // namespace McpVolumetricLighting
