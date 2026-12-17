// Copyright (c) 2025 EngineWire Contributors
#include "Domains/Inspect/Look/McpLookCamera.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookCaptureScope.h"

#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "TextureResource.h"

namespace McpLook {
namespace {
FString BuildCutWhy() {
  return FString::Printf(TEXT("pipelines the frame needs were still being precached after %.0f s, so it would miss what they draw"), BuildWaitSeconds);
}
} // namespace

FIntPoint FFrameCamera::ToTextureSteps(const FIntPoint &Size) {
  const auto Step = [](int32 Pixels) { return FMath::Max(1, FMath::RoundToInt(Pixels / 8.0)) * 8; };
  return FIntPoint(Step(Size.X), Step(Size.Y));
}

FFrameCamera::FFrameCamera(UWorld &InWorld, const FVector &Location, const FRotator &Rotation, float Fov, const FIntPoint &InSize, const FCameraOptions &Options)
    : World(InWorld), FrameSize(ToTextureSteps(InSize)), Deadline(FPlatformTime::Seconds() + BuildWaitSeconds) {
  if (!FApp::CanEverRender()) {
    return;
  }
  Variables = MakeUnique<FCaptureConsoleVariables>();
  HeldTime = MakeUnique<FHeldWorldTime>(World);
  Target.Reset(NewObject<UTextureRenderTarget2D>(GetTransientPackage()));
  Target->ClearColor = FLinearColor::Black;
  // 32-bit float through the render target format (InitCustomFormat takes PF_A32B32G32R32F only from 5.2), linear so a
  // final colour is read as the tone mapper wrote it.
  Target->RenderTargetFormat = RTF_RGBA32f;
  Target->bForceLinearGamma = true;
  Target->InitAutoFormat(FrameSize.X, FrameSize.Y);
  Target->UpdateResourceImmediate(true);
  Camera.Reset(NewObject<USceneCaptureComponent2D>(GetTransientPackage()));
  Camera->bCaptureEveryFrame = false;
  Camera->bCaptureOnMovement = false;
  Camera->bAlwaysPersistRenderingState = true;
  Camera->FOVAngle = Fov;
  Camera->ProjectionType = Options.bOrthographic ? ECameraProjectionMode::Orthographic : ECameraProjectionMode::Perspective;
  Camera->OrthoWidth = Options.OrthoWidth;
  Camera->TextureTarget = Target.Get();
  // As show flag settings, which the component applies to its flags whenever it registers (UpdateShowFlags sets the
  // flags back to the archetype's and then applies these), so they hold through any re-registration; flags set on
  // ShowFlags directly are lost at the next one.
  TArray<FEngineShowFlagsSetting> Flags;
  const auto Off = [&Flags](const TCHAR *Name) {
    FEngineShowFlagsSetting Setting;
    Setting.ShowFlagName = Name;
    Setting.Enabled = false;
    Flags.Add(Setting);
  };
  if (!Options.bTemporal) {
    for (const TCHAR *Name : {TEXT("AntiAliasing"), TEXT("TemporalAA"), TEXT("MotionBlur"), TEXT("ScreenPercentage")}) {
      Off(Name); // drawn at the frame's own size, each pixel its own: an upscale or a history would blend it with others
    }
  }
  if (!Options.bLensEffects) {
    for (const TCHAR *Name : {TEXT("Bloom"), TEXT("LensFlares"), TEXT("Grain"), TEXT("Vignette"), TEXT("LocalExposure")}) {
      Off(Name);
    }
  }
#if MCP_HAS_SCENE_CAPTURE_SET_SHOW_FLAG_SETTINGS
  Camera->SetShowFlagSettings(Flags);
#else
  Camera->ShowFlagSettings = Flags;
#endif
  if (Options.PostProcess.IsSet()) {
    Camera->PostProcessSettings = Options.PostProcess.GetValue();
    Camera->PostProcessBlendWeight = 1.f;
  }
  if (Options.ManualExposureBias.IsSet()) {
    FPostProcessSettings &Post = Camera->PostProcessSettings;
    Post.bOverride_AutoExposureMethod = true;
    Post.AutoExposureMethod = AEM_Manual;
    Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    Post.AutoExposureApplyPhysicalCameraExposure = false;
    Post.bOverride_AutoExposureBias = true;
    Post.AutoExposureBias = Options.ManualExposureBias.GetValue();
    Camera->PostProcessBlendWeight = 1.f;
  }
  Camera->SetWorldLocationAndRotation(Location, Rotation);
  Camera->RegisterComponentWithWorld(&World);
  FlushRenderingCommands();
  FinishBuilding(&World, Deadline, bBuildCut);
  if (!FrameSkyCaptured()) {
    FView Sky;
    Sky.Location = Location;
    Sky.Rotation = Rotation;
    Sky.Fov = Fov;
    Sky.Size = FrameSize;
    CaptureSkyLight(&World, Sky);
  }
}

FFrameCamera::~FFrameCamera() {
  if (Camera.IsValid()) {
    Camera->DestroyComponent();
  }
  if (Target.IsValid()) {
    Target->ReleaseResource();
  }
}

TArray<FLinearColor> FFrameCamera::Draw(ESceneCaptureSource Source, int32 Frames) {
  NotDrawn.Reset();
  if (!Camera.IsValid()) {
    NotDrawn = TEXT("the editor cannot render");
    return {};
  }
  if (bBuildCut) {
    NotDrawn = BuildCutWhy(); // the camera's wait is spent: a later frame would miss the same draws
    return {};
  }
  Camera->CaptureSource = Source;
  // Each draw a frame of the scene of its own, so the engine's history of scene texture sizes is this frame's.
  const auto DrawFrame = [this]() {
    if (World.Scene) {
      World.Scene->IncrementFrameNumber();
    }
    Camera->CaptureScene();
  };
  // Whatever the change since the last draw asked for (a material's pipelines, its shaders) is built before the frames
  // kept; the first draw also fills the scene texture history.
  for (int32 Pass = 0; Pass < 16; ++Pass) {
    DrawFrame();
    FlushRenderingCommands();
    if (!FinishBuilding(&World, Deadline, bBuildCut) && (!bFresh || Pass + 1 >= SceneTextureHistoryFrames)) {
      break;
    }
  }
  if (bBuildCut) {
    NotDrawn = BuildCutWhy();
    return {};
  }
  for (int32 Frame = 0; Frame < FMath::Clamp(Frames, 1, 64); ++Frame) {
    // The first frame the camera keeps is a cut: eye adaptation snaps to its target, as for a look (McpLookView.cpp).
    Camera->bCameraCutThisFrame = bCut;
    bCut = false;
    bFresh = false;
    DrawFrame();
  }
  TArray<FLinearColor> Pixels;
  Target->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels);
  if (Pixels.Num() != FrameSize.X * FrameSize.Y) {
    NotDrawn = TEXT("the editor cannot render (no frame was read back)");
    return {};
  }
  return Pixels;
}
void FFrameCamera::MoveTo(const FVector &Location, const FRotator &Rotation) {
  if (Camera.IsValid()) {
    Camera->SetWorldLocationAndRotation(Location, Rotation);
    bCut = true;
  }
}
void FFrameCamera::SetExposureBias(float Stops) {
  if (Camera.IsValid()) {
    Camera->PostProcessSettings.bOverride_AutoExposureBias = true;
    Camera->PostProcessSettings.AutoExposureBias = Stops;
    Camera->PostProcessBlendWeight = 1.f;
    bCut = true;
  }
}
} // namespace McpLook
