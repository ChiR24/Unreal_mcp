#include "Foundation/Viewport/McpPlayerPicture.h"

#include "EditorViewportClient.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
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

FString McpEffectInPicture(const UWorld *World, const FMatrix &ViewProjection) {
  for (TObjectIterator<UFXSystemComponent> It; It; ++It) {
    if (It->GetWorld() == World && It->IsRegistered() && It->IsVisible() && !McpPastPictureEdge(It->Bounds.GetBox(), ViewProjection)) {
      return It->GetOwner() ? McpActorRef(It->GetOwner()) : It->GetName();
    }
  }
  return FString();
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
