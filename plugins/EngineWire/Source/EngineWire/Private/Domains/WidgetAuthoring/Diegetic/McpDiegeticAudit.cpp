// Copyright (c) 2025 EngineWire Contributors
// audit_diegetic_hud: a diegetic HUD on an Actor Blueprint as it stands. Rules: wiring (a Widget Component in the space it was compiled for
// showing a Widget Blueprint, two-sided, no collision, its recipe there, at the scale it was solved for, not the actor's root); fits (its draw
// size holds the widget's laid-out size, so nothing is cut off); legible (its smallest text at least MinTextPixels tall
// at ReadDistance on each screen asked, fading out only past it); backed (every text on an opaque panel or a button, or
// with an outline or a shadow: the world behind a diegetic HUD is unknown); clear (each placed instance's panel, over
// the turn it makes to face the camera, inside no other actor's collision; one on the screen is inside nothing). On the screen
// the text keeps its size, its points scaled by the viewport's DPI, so legible holds at any distance it is shown.
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Domains/WidgetAuthoring/Diegetic/McpDiegetic.h"
#include "Foundation/BridgeHelpers/Blueprints/McpScsLookup.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "Components/WidgetComponent.h"
#include "Engine/Blueprint.h"
#if __has_include("Engine/OverlapResult.h")
#include "Engine/OverlapResult.h" // EngineTypes.h held FOverlapResult before
#else
#include "Engine/EngineTypes.h"
#endif
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "EngineUtils.h"
#include "WidgetBlueprint.h"

namespace McpDiegetic {
namespace {
TSharedPtr<FJsonValue> Pair(double A, double B) { return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(A), MakeShared<FJsonValueNumber>(B)}); }
double Round2(double V) { return FMath::RoundToDouble(V * 100.0) / 100.0; }

// The other actors the panel of Panel (Size cm) is inside, over the turn it makes to face the camera.
TArray<FString> Inside(UWorld &World, const UWidgetComponent &Panel, FVector2D Size, int32 Facing) {
  const FVector Half(2.0, Size.X * 0.5, Size.Y * 0.5);
  const double Reach = Facing == 2 ? Size.Size() * 0.5 : Half.Y;
  const FCollisionShape Shape = FCollisionShape::MakeBox(Facing == 0 ? Half : FVector(Reach, Reach, Facing == 2 ? Reach : Half.Z));
  const FQuat Turn = Facing == 0 ? Panel.GetComponentQuat() : FQuat::Identity;
  FCollisionQueryParams Params(TEXT("McpDiegeticClear"), false, Panel.GetOwner());
  FCollisionObjectQueryParams Objects(FCollisionObjectQueryParams::AllStaticObjects);
  Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
  TArray<FOverlapResult> Hits;
  World.OverlapMultiByObjectType(Hits, Panel.GetComponentLocation(), Turn, Objects, Shape, Params);
  TArray<FString> Out;
  for (const FOverlapResult &Hit : Hits) {
    if (const AActor *Other = Hit.GetActor()) {
      Out.AddUnique(Other->GetActorNameOrLabel());
    }
  }
  return Out;
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Actor, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  FSpec Asked;
  if (!ReadSpec(Payload, Asked, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  const FString &C = Asked.Component;
  USCS_Node *Node = Actor.SimpleConstructionScript ? FindScsNodeByName(Actor.SimpleConstructionScript, C) : nullptr;
  const UWidgetComponent *Panel = Node ? Cast<UWidgetComponent>(Node->ComponentTemplate) : nullptr;
  const UClass *Class = Actor.GeneratedClass;
  const UObject *Defaults = Class ? Class->GetDefaultObject() : nullptr;
  double Read = 0, Fade = 0, MinPx = 0, Solved = 0;
  FOptics Optics;
  // The axis kept is the cameraBlueprintPath camera's when it overrides the player's; its lens is read back below.
  if (!ReadOptics(Asked, Optics, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  int32 Facing = 0;
  const McpRecipeSteps::FVars V(Class ? *Class : *UObject::StaticClass(), Defaults);
  const bool bVars = Defaults && V.Scalar(*Var(C, TEXT("ReadDistance")), Read) && V.Scalar(*Var(C, TEXT("FadeDistance")), Fade) && V.Scalar(*Var(C, TEXT("Facing")), Facing) &&
                     V.Scalar(*Var(C, TEXT("MinTextPixels")), MinPx) && V.Scalar(*Var(C, TEXT("FieldOfView")), Optics.Fov) && V.Scalar(*Var(C, TEXT("Scale")), Solved) &&
                     V.Scalar(*Var(C, TEXT("CameraAspect")), Optics.Aspect);
  int32 Space = 0; // a HUD compiled before space screen has no Space variable: a world one
  V.Scalar(*Var(C, TEXT("Space")), Space);
  const bool bScreen = Space == 1;
  if (!Panel || !bVars) {
    OutWhy = FString::Printf(TEXT("%s has no diegetic HUD named %s: compile_diegetic_hud writes it"), *Actor.GetName(), *C);
    OutCode = TEXT("NOT_COMPILED");
    return nullptr;
  }
  UWidgetBlueprint *Widget = Panel->GetWidgetClass() ? Cast<UWidgetBlueprint>(Panel->GetWidgetClass()->ClassGeneratedBy) : nullptr;
  FMcpRuleJudge Judge;
  const double Scale = Panel->GetRelativeScale3D().Z;
  const FVector2D Draw = Panel->GetDrawSize();
  Judge(TEXT("wiring"), Panel->GetWidgetSpace() == (bScreen ? EWidgetSpace::Screen : EWidgetSpace::World),
        FString::Printf(TEXT("%s is drawn %s, compiled for %s"), *C, bScreen ? TEXT("in the world") : TEXT("on the screen"), bScreen ? TEXT("the screen") : TEXT("the world")));
  Judge(TEXT("wiring"), Widget != nullptr, FString::Printf(TEXT("%s shows no Widget Blueprint"), *C));
  Judge(TEXT("wiring"), Panel->GetTwoSided() && Panel->GetCollisionEnabled() == ECollisionEnabled::NoCollision, FString::Printf(TEXT("%s is one-sided or blocks"), *C));
  Judge(TEXT("wiring"), McpBlueprintBehaviour::FindOwned(&Actor, Tag(C)).Num() > 0, FString::Printf(TEXT("%s's fade and facing graph is missing"), *C));
  Judge(TEXT("wiring"), FMath::IsNearlyEqual(Scale, Solved, 1e-4), FString::Printf(TEXT("%s is scaled %g, solved for %g"), *C, Scale, Solved));
  const bool bRoot = Actor.SimpleConstructionScript->GetRootNodes().Contains(Node) && !Cast<AActor>(Defaults)->GetRootComponent();
  Judge(TEXT("wiring"), !bRoot, FString::Printf(TEXT("%s is the actor's root: it is placed, scaled and turned as the actor is"), *C));
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  FIntPoint Desired = FIntPoint::ZeroValue;
  FString Why;
  if (Widget && DesiredSize(*Widget, Desired, Why)) {
    Judge(TEXT("fits"), Draw.X + 0.5 >= Desired.X && Draw.Y + 0.5 >= Desired.Y,
          FString::Printf(TEXT("%s draws %gx%g but %s lays out at %dx%d: its edges are cut off"), *C, Draw.X, Draw.Y, *Widget->GetName(), Desired.X, Desired.Y));
    Out->SetField(TEXT("desiredSize"), Pair(Desired.X, Desired.Y));
  } else {
    Judge(TEXT("fits"), false, Widget ? Why : TEXT("no widget to lay out"));
  }
  const FTextScan Texts = Widget ? ReadTexts(*Widget) : FTextScan();
  TArray<TSharedPtr<FJsonValue>> Legible;
  Judge(TEXT("legible"), Fade > Read, FString::Printf(TEXT("%s fades out by %g cm, before its read distance %g cm"), *C, Fade, Read));
  for (const FIntPoint &Size : Texts.Smallest > 0 ? Asked.Resolutions : TArray<FIntPoint>()) {
    const double Px = bScreen ? ScreenTextPixels(Texts.Smallest, Size) : TextPixels(Texts.Smallest, Scale, Read, Optics, Size);
    Judge(TEXT("legible"), Px + 1e-6 >= MinPx, FString::Printf(TEXT("%s (%g pt) is %.1f px at %g cm on %dx%d, under %g"), *Texts.SmallestName, Texts.Smallest, Px, Read, Size.X, Size.Y, MinPx));
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("resolution"), FString::Printf(TEXT("%dx%d"), Size.X, Size.Y));
    Row->SetNumberField(TEXT("pixelsAtReadDistance"), Round2(Px));
    Row->SetNumberField(TEXT("legibleTo"), bScreen ? Fade : FMath::RoundToDouble(LegibleTo(Texts.Smallest, Scale, MinPx, Optics, Size)));
    Legible.Add(MakeShared<FJsonValueObject>(Row));
  }
  for (const FString &Text : Texts.Unbacked) {
    Judge(TEXT("backed"), false, FString::Printf(TEXT("%s stands on the world: no opaque panel behind it, no outline, no shadow"), *Text));
  }
  Judge(TEXT("backed"), true, FString());
  int32 Placed = 0;
  for (TActorIterator<AActor> It(&World); It && Class; ++It) {
    if (!It->IsA(Class)) {
      continue;
    }
    for (const UActorComponent *Each : It->GetComponents()) {
      const UWidgetComponent *Live = Each && Each->GetName() == C ? Cast<UWidgetComponent>(Each) : nullptr;
      if (Live && !bScreen) {
        const TArray<FString> Hits = Inside(World, *Live, Draw * Live->GetComponentScale().Z, Facing);
        Judge(TEXT("clear"), Hits.Num() == 0, FString::Printf(TEXT("%s's %s is inside %s"), *It->GetActorNameOrLabel(), *C, *FString::Join(Hits, TEXT(", "))));
      }
      Placed += Live ? 1 : 0;
    }
  }
  Out->SetStringField(TEXT("verdict"), Judge.Failed() > 0 ? TEXT("fail") : TEXT("pass"));
  Out->SetStringField(TEXT("component"), C);
  Out->SetStringField(TEXT("widgetPath"), Widget ? FPackageName::ObjectPathToPackageName(Widget->GetPathName()) : FString());
  Out->SetStringField(TEXT("space"), bScreen ? TEXT("screen") : TEXT("world"));
  Out->SetStringField(TEXT("facing"), FacingName(static_cast<EFacing>(FMath::Clamp(Facing, 0, 2))));
  Out->SetNumberField(TEXT("scale"), Scale);
  Out->SetField(TEXT("drawSize"), Pair(Draw.X, Draw.Y));
  if (!bScreen) {
    Out->SetField(TEXT("panelSize"), Pair(Round2(Draw.X * Scale), Round2(Draw.Y * Scale)));
  }
  Out->SetNumberField(TEXT("readDistance"), Read);
  Out->SetNumberField(TEXT("fieldOfView"), Optics.Fov);
  Out->SetNumberField(TEXT("cameraAspectRatio"), Optics.Aspect);
  Out->SetStringField(TEXT("keeps"), Optics.Constraint == AspectRatio_MaintainXFOV ? TEXT("horizontal") : Optics.Constraint == AspectRatio_MaintainYFOV ? TEXT("vertical") : TEXT("major axis"));
  Out->SetNumberField(TEXT("fadeDistance"), Fade);
  Out->SetNumberField(TEXT("texts"), Texts.Texts);
  if (Texts.Smallest > 0) {
    Out->SetStringField(TEXT("smallestText"), Texts.SmallestName);
    Out->SetNumberField(TEXT("smallestPoints"), Texts.Smallest);
  }
  Out->SetArrayField(TEXT("legible"), Legible);
  Out->SetNumberField(TEXT("placed"), Placed);
  Judge.WriteInto(Out, {TEXT("wiring"), TEXT("fits"), TEXT("legible"), TEXT("backed"), TEXT("clear")});
  return Out;
}
} // namespace McpDiegetic
