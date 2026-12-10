// Copyright (c) 2025 EngineWire Contributors
#include "Domains/Lighting/McpLightingCapture.h"
#include "Domains/Render/McpRenderCaptureStreaming.h"

#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "TextureResource.h"

namespace McpLightingCapture {
TArray<FLinearColor> Steady(UWorld &World, const FVector &Location, const FRotator &Rotation, float Fov, const FIntPoint &Size, ESceneCaptureSource Source) {
  UTextureRenderTarget2D *Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
  Target->ClearColor = FLinearColor::Black;
  Target->InitCustomFormat(Size.X, Size.Y, PF_A32B32G32R32F, true);
  Target->UpdateResourceImmediate(true);
  USceneCaptureComponent2D *Camera = NewObject<USceneCaptureComponent2D>(GetTransientPackage());
  Camera->bCaptureEveryFrame = false;
  Camera->bCaptureOnMovement = false;
  Camera->bAlwaysPersistRenderingState = true;
  Camera->CaptureSource = Source;
  Camera->FOVAngle = Fov;
  Camera->TextureTarget = Target;
  Camera->SetWorldLocationAndRotation(Location, Rotation);
  Camera->RegisterComponentWithWorld(&World);
  // Textures streamed in for this view first, as capture_scene does: the frames settle on its lighting, not on mips
  // still arriving.
  McpRenderHandlers::StreamForCapture(Camera, nullptr, 10.0f);
  TArray<FLinearColor> Pixels;
  FTextureRenderTargetResource *Resource = Target->GameThread_GetRenderTargetResource();
  const auto Mean = [](const TArray<FLinearColor> &Frame) {
    double Sum = 0;
    for (const FLinearColor &P : Frame) {
      Sum += P.GetLuminance();
    }
    return Frame.Num() > 0 ? Sum / Frame.Num() : 0.0;
  };
  double Last = -1;
  for (int32 Frame = 0; Resource && Frame < 16; ++Frame) {
    Camera->CaptureScene();
    Resource->ReadLinearColorPixels(Pixels);
    const double Now = Mean(Pixels);
    if (Frame > 0 && FMath::Abs(Now - Last) <= 0.005 * FMath::Max(Last, 1e-6)) {
      break;
    }
    Last = Now;
  }
  Camera->DestroyComponent();
  return Pixels;
}
} // namespace McpLightingCapture
