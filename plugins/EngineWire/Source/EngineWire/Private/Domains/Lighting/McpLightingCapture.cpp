// Copyright (c) 2025 EngineWire Contributors
#include "Domains/Lighting/McpLightingCapture.h"
#include "Domains/Inspect/Look/McpLook.h"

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
  bool bCut = false;
  // What the level has asked to build is finished first, and again after each frame: a material, mesh or texture this
  // view draws for the first time is drawn as the engine's stand-in until it is built, so a frame that asked for one
  // is not a settled frame (a lighting solve once measured 11% of a view lit, then 66% once the shaders were done).
  McpLook::FinishBuilding(&World, FPlatformTime::Seconds() + 30.0, bCut);
  for (int32 Frame = 0; Resource && Frame < 16; ++Frame) {
    Camera->CaptureScene();
    Resource->ReadLinearColorPixels(Pixels);
    const bool bBuilt = McpLook::FinishBuilding(&World, FPlatformTime::Seconds() + 30.0, bCut);
    const double Now = Mean(Pixels);
    if (!bBuilt && Frame > 0 && FMath::Abs(Now - Last) <= 0.005 * FMath::Max(Last, 1e-6)) {
      break;
    }
    Last = Now;
  }
  Camera->DestroyComponent();
  return Pixels;
}
} // namespace McpLightingCapture
