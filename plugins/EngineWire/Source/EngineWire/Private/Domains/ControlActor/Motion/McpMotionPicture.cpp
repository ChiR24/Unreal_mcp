// sample_motion's picture: whether the player still sees the watched actor. A camera that lags a long fall leaves its
// own pawn below the screen, which no sample of where the pawn is could show.
#include "Domains/ControlActor/Motion/McpMotionRun.h"

#include "Domains/ControlActor/Motion/McpMotionJudge.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Foundation/Viewport/McpPlayerPicture.h"

#include "Components/MeshComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

namespace {
// Actor's drawn meshes, or all that is drawn of it when it has none: the box of an effect (a dust trail still on screen)
// would hide that its rider is not.
FBox McpBodyBounds(const AActor &Actor) {
  FBox Box(ForceInit);
  TInlineComponentArray<UMeshComponent *> Meshes(&Actor);
  for (const UMeshComponent *Mesh : Meshes) {
    if (McpPlacement::IsDrawnPart(Mesh)) {
      Box += Mesh->Bounds.GetBox();
    }
  }
  return Box.IsValid ? Box : McpPlacement::DrawnBounds(Actor);
}
} // namespace

bool McpParseMotionPicture(const TSharedPtr<FJsonObject> &Payload, FMcpMotionRun &Run, FString &Error) {
  Run.bPicture = GetJsonBoolField(Payload, TEXT("picture"), false) || McpMotionJudge::Names(Run.Judge, TEXT("outOfPicture"));
  if (Run.bPicture && !Run.World->GetFirstLocalPlayerFromController()) {
    Error = TEXT("picture (outOfPicture) needs a player looking at the game, and none is: Simulate has no player. Start Play "
                 "(control_editor play), or pass startPlay true.");
    return false;
  }
  return true;
}

void McpSampleMotionPicture(FMcpMotionRun &Run, const AActor &Actor, FJsonObject &Sample, double GameTime) {
  FMatrix Picture;
  if (!Run.bPicture || !McpPlayerPicture(Actor.GetWorld(), Picture)) {
    return;
  }
  if (Run.LastInPicture < 0.0) {
    // The first look. A window just put back on screen has no size for a sample or two, and nothing had left it then.
    for (const TSharedPtr<FJsonValue> &Earlier : Run.Samples) {
      Earlier->AsObject()->SetNumberField(TEXT("outOfPicture"), 0.0);
    }
  }
  const TCHAR *Edge = McpPastPictureEdge(McpBodyBounds(Actor), Picture);
  if (!Edge || Run.LastInPicture < 0.0) {
    Run.LastInPicture = GameTime;
  }
  const double Out = McpRoundTo(GameTime - Run.LastInPicture, 1000.0);
  Sample.SetNumberField(TEXT("outOfPicture"), Out);
  // Out from the first look on counts from there: a camera in its first frame may not have reached its pawn yet.
  const bool bLeft = Edge && Out > 0.0;
  if (bLeft && !Run.bLeftPicture) {
    const TSharedPtr<FJsonObject> Left = MakeShared<FJsonObject>();
    Left->SetNumberField(TEXT("from"), McpRoundTo(Run.LastInPicture - Run.StartGame, 1000.0));
    Left->SetStringField(TEXT("edge"), Edge);
    Left->SetArrayField(TEXT("location"), McpHandlerUtils::RoundedVectorToJsonArray(Actor.GetActorLocation()));
    const APlayerController *Player = Actor.GetWorld()->GetFirstLocalPlayerFromController()->PlayerController;
    if (const AActor *Camera = Player ? Player->GetViewTarget() : nullptr) {
      Left->SetStringField(TEXT("camera"), McpActorRef(Camera));
    }
    Run.LeftPicture.Add(MakeShared<FJsonValueObject>(Left));
  }
  if (bLeft) {
    Run.LeftPicture.Last()->AsObject()->SetNumberField(TEXT("seconds"), Out);
  }
  Run.bLeftPicture = bLeft;
}
