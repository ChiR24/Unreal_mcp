// Copyright (c) 2025 EngineWire Contributors
#include "Domains/Lighting/McpLightingCapture.h"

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
  Camera->CaptureScene();
  Camera->CaptureScene();
  TArray<FLinearColor> Pixels;
  Target->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels);
  Camera->DestroyComponent();
  return Pixels;
}
} // namespace McpLightingCapture
