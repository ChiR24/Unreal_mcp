// Copyright (c) 2025 EngineWire Contributors
// A camera for frames compared pixel by pixel: one scene capture kept across many draws, so eye adaptation and Lumen's
// history carry from one frame to the next as a camera's would, drawn under the look's capture scope (the held clock,
// scene textures exactly the frame's size, the whole sky captured: McpLookCaptureScope.h) and only once the editor has
// built what the scene asks for (FinishBuilding: a post-process material whose pipeline is still being precached is
// skipped, not drawn late). The camera waits for that building once, BuildWaitSeconds from its making over every frame
// it draws, as a settled capture does: a frame still missing pipelines then is not returned, since it would be judged
// without what they draw. Temporal anti-aliasing, motion blur and screen percentage can be turned off, since jitter
// differs between frames exactly along contours and an upscale spreads each pixel into its neighbours; bloom, lens
// flares, grain, vignette and local exposure too, for frames read as exact colours.
#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "Engine/Scene.h"
#include "UObject/StrongObjectPtr.h"

class UWorld;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;

namespace McpLook {
struct FHeldWorldTime;
struct FCaptureConsoleVariables;

struct FCameraOptions {
  bool bTemporal = true; // anti-aliasing, motion blur and screen percentage (an upscale from a smaller frame)
  bool bLensEffects = true; // bloom, lens flares, grain, vignette, local exposure
  bool bOrthographic = false; // parallel rays, OrthoWidth cm across (a measurement frame whose view direction must not vary)
  float OrthoWidth = 0.f;
  // Set: manual exposure at this bias (stops, no physical camera) instead of the scene's, so frames compared across a
  // change of the light keep one exposure.
  TOptional<float> ManualExposureBias;
  // Set: a camera's own post-process settings (its depth of field, its exposure, its grading) drawn at full weight, as a
  // render through that camera draws them; ManualExposureBias still wins over its exposure.
  TOptional<FPostProcessSettings> PostProcess;
};

class ENGINEWIRE_API FFrameCamera {
public:
  // Size is rounded to whole steps of 8, the step the engine sizes scene textures in; Size() is what it draws.
  FFrameCamera(UWorld &World, const FVector &Location, const FRotator &Rotation, float Fov, const FIntPoint &Size, const FCameraOptions &Options = FCameraOptions());
  ~FFrameCamera();
  FFrameCamera(const FFrameCamera &) = delete;
  FFrameCamera &operator=(const FFrameCamera &) = delete;

  // Draws Frames frames of Source (after the frames the scene textures and anything still building need) and reads the
  // last, Size().X * Size().Y row major; empty when the editor cannot render, or when pipelines the frame needs were
  // still being precached at the camera's deadline (NotDrawnWhy says which).
  TArray<FLinearColor> Draw(ESceneCaptureSource Source, int32 Frames = 2);
  // Why the last Draw returned no frame, as a phrase ("the editor cannot render", ...); empty after a frame was drawn.
  const FString &NotDrawnWhy() const { return NotDrawn; }
  // Moves the camera for the next Draw, which then starts with a cut (eye adaptation snaps to the new view) but keeps
  // the scene texture history it has: many views of one size drawn by one camera, without a capture made for each.
  void MoveTo(const FVector &Location, const FRotator &Rotation);
  // Draws the next frames at this exposure compensation (stops, as AutoExposureBias: over the metered exposure, or the
  // manual exposure itself when the camera's is manual), starting with a cut so eye adaptation snaps to it.
  void SetExposureBias(float Stops);
  FIntPoint Size() const { return FrameSize; }
  static FIntPoint ToTextureSteps(const FIntPoint &Size);

private:
  UWorld &World;
  FIntPoint FrameSize;
  TUniquePtr<FCaptureConsoleVariables> Variables;
  TUniquePtr<FHeldWorldTime> HeldTime;
  TStrongObjectPtr<USceneCaptureComponent2D> Camera;
  TStrongObjectPtr<UTextureRenderTarget2D> Target;
  bool bCut = true;
  bool bFresh = true; // no frame drawn yet: the scene texture history is still to fill
  double Deadline = 0.0; // FPlatformTime::Seconds until which building is waited for
  bool bBuildCut = false; // pipelines were still precaching at Deadline
  FString NotDrawn;
};
} // namespace McpLook
