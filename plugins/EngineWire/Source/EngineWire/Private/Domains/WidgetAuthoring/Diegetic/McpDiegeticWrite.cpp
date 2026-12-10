// Copyright (c) 2025 EngineWire Contributors
// What compile_diegetic_hud writes. The Widget Component on the Blueprint's construction script (made when missing,
// under attachTo or the actor's root; one already there keeps its place): world space, the Widget Blueprint's class, its draw size, centred,
// two-sided, translucent, no collision or shadow, at the offset, scaled to the solved size. Then the recipe: its
// tuning as variables, and on Tick, from the first player's camera: the distance, an opacity that falls from 1 at
// ReadDistance to 0 at FadeDistance (hidden at 0), and, unless Facing is 0 (fixed), the component turned to face the
// camera about the vertical axis (1) or fully (2). On the screen (space screen) it is drawn by Slate, which the tint
// never reaches: the widget's own render opacity fades it, and nothing turns it.
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Domains/WidgetAuthoring/Diegetic/McpDiegetic.h"
#include "Foundation/BridgeHelpers/Blueprints/McpScsLookup.h"

#include "Components/WidgetComponent.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "WidgetBlueprint.h"

namespace McpDiegetic {
namespace {
const TCHAR *const SceneClass = TEXT("/Script/Engine.SceneComponent");
const TCHAR *const WidgetComponentClass = TEXT("/Script/UMG.WidgetComponent");
const TCHAR *const CameraClass = TEXT("/Script/Engine.PlayerCameraManager");
const TCHAR *const Category = TEXT("Diegetic");
} // namespace

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec, const FOptics &Optics, double Scale) {
  using namespace McpRecipeSteps;
  const FString &C = Spec.Component;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Diegetic HUD: a widget shown in the world, faded out past where its text can be read and turned to the camera."));
  Out->SetStringField(TEXT("tag"), Tag(C));
  Out->SetArrayField(TEXT("variables"), {Variable(Var(C, TEXT("ReadDistance")), TEXT("Double"), Num(Spec.ReadDistance), true, Category),
                                         Variable(Var(C, TEXT("FadeDistance")), TEXT("Double"), Num(Spec.ReadDistance * (1.0 + Spec.FadeBand)), true, Category),
                                         Variable(Var(C, TEXT("Facing")), TEXT("Int"), FString::FromInt(static_cast<int32>(Spec.Facing)), true, Category),
                                         Variable(Var(C, TEXT("MinTextPixels")), TEXT("Double"), Num(Spec.MinTextPixels), true, Category),
                                         Variable(Var(C, TEXT("FieldOfView")), TEXT("Double"), Num(Optics.Fov), true, Category),
                                         Variable(Var(C, TEXT("CameraAspect")), TEXT("Double"), Num(Optics.Aspect), true, Category),
                                         Variable(Var(C, TEXT("Scale")), TEXT("Double"), Num(Scale), false, Category),
                                         Variable(Var(C, TEXT("Space")), TEXT("Int"), Spec.bScreen ? TEXT("1") : TEXT("0"), false, Category)});
  const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
  Hook->SetStringField(TEXT("id"), TEXT("dgTick"));
  Hook->SetStringField(TEXT("event"), TEXT("Tick"));
  Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});
  FWriter W(TEXT("dg"), TEXT("$dgTick.then"));
  const FString Camera = W.Pure(TEXT("GetPlayerCameraManager"), StaticsLib, {{TEXT("PlayerIndex"), TEXT("0")}});
  W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Camera}}));
  const FString Eye = W.Pure(TEXT("GetCameraLocation"), CameraClass, {{TEXT("self"), Camera}});
  const FString Panel = W.Get(C);
  const FString Here = W.Pure(TEXT("K2_GetComponentLocation"), SceneClass, {{TEXT("self"), Panel}});
  const FString Away = W.Pure(TEXT("Vector_Distance"), MathLib, {{TEXT("V1"), Here}, {TEXT("V2"), Eye}});
  const FString Alpha = W.Pure(TEXT("MapRangeClamped"), MathLib, {{TEXT("Value"), Away}, {TEXT("InRangeA"), W.Get(Var(C, TEXT("ReadDistance")))},
                                                                  {TEXT("InRangeB"), W.Get(Var(C, TEXT("FadeDistance")))}, {TEXT("OutRangeA"), TEXT("1")}, {TEXT("OutRangeB"), TEXT("0")}});
  W.Call(TEXT("SetVisibility"), SceneClass, {{TEXT("self"), Panel}, {TEXT("bNewVisibility"), W.Op(TEXT("Greater_DoubleDouble"), Alpha, TEXT("0"))}, {TEXT("bPropagateToChildren"), TEXT("true")}});
  if (Spec.bScreen) {
    const FString Shown = W.Pure(TEXT("GetUserWidgetObject"), WidgetComponentClass, {{TEXT("self"), Panel}});
    W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Shown}}));
    W.Call(TEXT("SetRenderOpacity"), TEXT("/Script/UMG.Widget"), {{TEXT("self"), Shown}, {TEXT("InOpacity"), Alpha}});
    Out->SetArrayField(TEXT("eventGraph"), W.S.Out);
    return Out;
  }
  W.Call(TEXT("SetTintColorAndOpacity"), WidgetComponentClass,
         {{TEXT("self"), Panel}, {TEXT("NewTintColorAndOpacity"), W.Pure(TEXT("MakeColor"), MathLib, {{TEXT("R"), TEXT("1")}, {TEXT("G"), TEXT("1")}, {TEXT("B"), TEXT("1")}, {TEXT("A"), Alpha}})}});
  const FString Facing = W.Get(Var(C, TEXT("Facing")));
  W.If(W.Op(TEXT("Greater_IntInt"), Facing, TEXT("0")));
  const FString Look = W.Pure(TEXT("FindLookAtRotation"), MathLib, {{TEXT("Start"), Here}, {TEXT("Target"), Eye}});
  const FString Upright = W.Pure(TEXT("MakeRotator"), MathLib, {{TEXT("Roll"), TEXT("0")}, {TEXT("Pitch"), TEXT("0")}, {TEXT("Yaw"), W.Pure(TEXT("BreakRotator"), MathLib, {{TEXT("InRot"), Look}}, TEXT("Yaw"))}});
  const FString Turn = W.Pure(TEXT("SelectRotator"), MathLib, {{TEXT("A"), Look}, {TEXT("B"), Upright}, {TEXT("bPickA"), W.Op(TEXT("EqualEqual_IntInt"), Facing, TEXT("2"))}});
  W.Call(TEXT("K2_SetWorldRotation"), SceneClass, {{TEXT("self"), Panel}, {TEXT("NewRotation"), Turn}, {TEXT("bSweep"), TEXT("false")}, {TEXT("bTeleport"), TEXT("true")}});
  Out->SetArrayField(TEXT("eventGraph"), W.S.Out);
  return Out;
}

bool WriteComponent(UBlueprint &Actor, UWidgetBlueprint &Widget, const FSpec &Spec, FIntPoint DrawSize, double Scale, FString &OutWhy) {
  USimpleConstructionScript *SCS = Actor.SimpleConstructionScript;
  const AActor *Defaults = Actor.GeneratedClass ? Cast<AActor>(Actor.GeneratedClass->GetDefaultObject()) : nullptr;
  if (!SCS || !Defaults) {
    OutWhy = FString::Printf(TEXT("%s is not an Actor Blueprint"), *Actor.GetName());
    return false;
  }
  if (!Widget.GeneratedClass || !Widget.GeneratedClass->IsChildOf(UUserWidget::StaticClass())) {
    OutWhy = FString::Printf(TEXT("%s has no compiled widget class"), *Widget.GetName());
    return false;
  }
  USCS_Node *Node = FindScsNodeByName(SCS, Spec.Component);
  if (Node && !Cast<UWidgetComponent>(Node->ComponentTemplate)) {
    OutWhy = FString::Printf(TEXT("%s already has a %s named %s: give componentName another name"), *Actor.GetName(), *GetNameSafe(Node->ComponentClass), *Spec.Component);
    return false;
  }
  USCS_Node *AddedRoot = nullptr; // the scene root made here, taken out again when the panel is not added
  if (!Node) {
    USCS_Node *Parent = Spec.AttachTo.IsEmpty() ? nullptr : FindScsNodeByName(SCS, Spec.AttachTo);
    UActorComponent *Native = nullptr;
    for (UActorComponent *Each : Defaults->GetComponents()) {
      Native = !Parent && !Spec.AttachTo.IsEmpty() && Each && Each->GetName().Equals(Spec.AttachTo, ESearchCase::IgnoreCase) ? Each : Native;
    }
    if (!Spec.AttachTo.IsEmpty() && !Parent && !Cast<USceneComponent>(Native)) {
      OutWhy = FString::Printf(TEXT("attachTo: %s has no scene component named %s"), *Actor.GetName(), *Spec.AttachTo);
      return false;
    }
    Actor.Modify();
    SCS->Modify();
    // Under the actor's root, never as it: a root is placed, scaled and turned as the actor is, so the panel would lose
    // its offset and size, and turning it to the camera would turn the actor. With no native root, the construction
    // script's scene root takes it (one is made, as the editor makes it, when there is none).
    if (Spec.AttachTo.IsEmpty() && !Defaults->GetRootComponent()) {
      for (USCS_Node *Root : SCS->GetRootNodes()) {
        Parent = !Parent && Root && Cast<USceneComponent>(Root->ComponentTemplate) ? Root : Parent;
      }
      if (!Parent) {
        Parent = AddedRoot = McpAddScsNode(SCS, USceneComponent::StaticClass(), USceneComponent::GetDefaultSceneRootVariableName());
      }
    }
    Node = McpAddScsNode(SCS, UWidgetComponent::StaticClass(), FName(*Spec.Component), Parent);
    if (Node && Native) {
      Node->SetParent(Cast<USceneComponent>(Native));
    }
  }
  UWidgetComponent *Panel = Node ? Cast<UWidgetComponent>(Node->ComponentTemplate) : nullptr;
  if (!Panel) {
    if (Node) {
      SCS->RemoveNode(Node);
    }
    if (AddedRoot) {
      SCS->RemoveNode(AddedRoot);
    }
    OutWhy = FString::Printf(TEXT("could not add the component %s"), *Spec.Component);
    return false;
  }
  Panel->Modify();
  Panel->SetWidgetSpace(Spec.bScreen ? EWidgetSpace::Screen : EWidgetSpace::World);
  Panel->SetWidgetClass(Widget.GeneratedClass.Get());
  Panel->SetDrawAtDesiredSize(false);
  Panel->SetDrawSize(FVector2D(DrawSize));
  Panel->SetPivot(FVector2D(0.5, Spec.bScreen ? 1.0 : 0.5)); // on the screen it stands on the point
  Panel->SetTwoSided(true);
  Panel->SetBlendMode(EWidgetBlendMode::Transparent);
  Panel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
  Panel->SetGenerateOverlapEvents(false);
  Panel->SetCastShadow(false);
  Panel->SetRelativeLocation_Direct(Spec.Offset);
  Panel->SetRelativeRotation_Direct(Spec.Facing == EFacing::Fixed ? Spec.Rotation : FRotator::ZeroRotator);
  Panel->SetRelativeScale3D_Direct(FVector(Scale));
  FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(&Actor);
  FKismetEditorUtilities::CompileBlueprint(&Actor);
  return true;
}
} // namespace McpDiegetic
