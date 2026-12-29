#include "Foundation/Viewport/McpPlayerPicture.h"

#include "Camera/PlayerCameraManager.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EditorViewportClient.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "NiagaraComponent.h"
#include "NiagaraSystemInstanceController.h"
#include "Particles/ParticleSystemComponent.h"
#include "SceneView.h"
#include "UObject/UObjectIterator.h"
#include "UnrealClient.h"

bool McpPlayerPicture(const UWorld *World, FMatrix &OutViewProjection) {
  const ULocalPlayer *Player = World ? World->GetFirstLocalPlayerFromController() : nullptr;
  FSceneViewProjectionData View;
  if (!Player || !Player->ViewportClient || !Player->GetProjectionData(Player->ViewportClient->Viewport, View)) {
    return false;
  }
  OutViewProjection = View.ComputeViewProjectionMatrix();
  return true;
}

float McpPlayerAngleAcross(const APlayerController &Player, FIntPoint Size) {
  const APlayerCameraManager *Eyes = Player.PlayerCameraManager;
  FMinimalViewInfo Seen;
  if (Eyes) {
#if MCP_HAS_CAMERA_CACHE_VIEW
    Seen = Eyes->GetCameraCacheView();
#else
    Seen = Eyes->GetCameraCachePOV();
#endif
  }
  const ULocalPlayer *Local = Player.GetLocalPlayer();
  if (!Local || !Local->ViewportClient || !Local->ViewportClient->Viewport || Seen.bConstrainAspectRatio ||
      Seen.ProjectionMode != ECameraProjectionMode::Perspective) {
    return Seen.FOV;
  }
  FSceneViewProjectionData Drawn;
  Drawn.SetViewRectangle(FIntRect(FIntPoint::ZeroValue, Size));
  FMinimalViewInfo::CalculateProjectionMatrixGivenView(Seen, Local->AspectRatioAxisConstraint, Local->ViewportClient->Viewport, Drawn);
  return float(FMath::RadiansToDegrees(2.0 * FMath::Atan(1.0 / Drawn.ProjectionMatrix.M[0][0])));
}

FMatrix McpViewportPicture(FEditorViewportClient &Client) {
  const FIntPoint Size = Client.Viewport ? Client.Viewport->GetSizeXY() : FIntPoint::ZeroValue;
  if (Size.X > 0 && Size.Y > 0) {
    // As the editor draws it: the axis the user's field of view is measured on, and the bars of a camera it looks through.
    FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Client.Viewport, Client.GetScene(), Client.EngineShowFlags));
    return Client.CalcSceneView(&Family)->SceneViewInitOptions.ComputeViewProjectionMatrix();
  }
  // An editor started minimized has given its viewport no size yet: a common shape stands in.
  FSceneViewProjectionData View;
  View.ViewOrigin = Client.GetViewLocation();
  // Unreal's view space looks down +Z with +X right and +Y up; the camera looks down its +X.
  View.ViewRotationMatrix = FInverseRotationMatrix(Client.GetViewRotation()) *
                            FMatrix(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
  View.ProjectionMatrix = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(Client.ViewFOV * 0.5f), 16.0f, 9.0f, GNearClippingPlane);
  return View.ComputeViewProjectionMatrix();
}

namespace {
constexpr float RunFor = 3.0f; // seconds: most looping effects have filled out by then
constexpr float RunStep = 1.0f / 30.0f; // these add up to a hair under RunFor
TArray<TWeakObjectPtr<UNiagaraComponent>> RunOn; // for the picture under way, which may take several passes

bool StandsInPicture(const UFXSystemComponent &Effect, const UWorld *World, const FMatrix &ViewProjection) {
  return World && !World->IsGameWorld() && Effect.GetWorld() == World && Effect.IsRegistered() && Effect.IsVisible() &&
         !McpPastPictureEdge(Effect.Bounds.GetBox(), ViewProjection);
}

// The seconds Effect has run; negative when nothing of it runs.
float RunSeconds(const UNiagaraComponent &Effect) {
  const FNiagaraSystemInstanceControllerConstPtr Running = Effect.GetSystemInstanceController();
  return Running.IsValid() && Running->IsValid() ? Running->GetAge() : -1.0f;
}
} // namespace

FString McpEffectInPicture(const UWorld *World, const FMatrix &ViewProjection) {
  for (TObjectIterator<UParticleSystemComponent> It; It; ++It) {
    if (StandsInPicture(**It, World, ViewProjection)) {
      return It->GetOwner() ? McpActorRef(It->GetOwner()) : It->GetName();
    }
  }
  return FString();
}

void McpRunEffectsInPicture(const UWorld *World, const FMatrix &ViewProjection) {
  const double StopAt = FPlatformTime::Seconds() + 0.5;
  for (TObjectIterator<UNiagaraComponent> It; It && FPlatformTime::Seconds() < StopAt; ++It) {
    const float Ran = RunSeconds(**It);
    if (Ran > RunFor - RunStep || (Ran < 0.0f && !It->bAutoActivate) || !StandsInPicture(**It, World, ViewProjection)) {
      continue;
    }
    if (Ran < 0.0f) {
      It->Activate(true); // its system was still compiling when the level came up: it waits for a tick, and none comes
    }
    It->AdvanceSimulation(FMath::RoundToInt(RunFor / RunStep), RunStep);
    RunOn.AddUnique(*It);
  }
}

void McpResetEffectsRun() {
  for (const TWeakObjectPtr<UNiagaraComponent> &Effect : RunOn) {
    if (Effect.IsValid() && Effect->IsRegistered()) {
      Effect->ResetSystem();
    }
  }
  RunOn.Reset();
}

const TCHAR *McpPastPictureEdge(const FBox &Box, const FMatrix &ViewProjection) {
  int32 Past[5] = {};
  for (int32 Corner = 0; Corner < 8; ++Corner) {
    const FVector4 At = ViewProjection.TransformFVector4(FVector4(Corner & 1 ? Box.Max.X : Box.Min.X, Corner & 2 ? Box.Max.Y : Box.Min.Y,
                                                                  Corner & 4 ? Box.Max.Z : Box.Min.Z, 1.0));
    Past[0] += At.W <= 0.0;
    Past[1] += At.Y < -At.W;
    Past[2] += At.Y > At.W;
    Past[3] += At.X < -At.W;
    Past[4] += At.X > At.W;
  }
  static const TCHAR *const Edges[] = {TEXT("behind"), TEXT("bottom"), TEXT("top"), TEXT("left"), TEXT("right")};
  for (int32 Edge = 0; Edge < 5; ++Edge) {
    if (Past[Edge] == 8) {
      return Edges[Edge];
    }
  }
  return nullptr;
}
