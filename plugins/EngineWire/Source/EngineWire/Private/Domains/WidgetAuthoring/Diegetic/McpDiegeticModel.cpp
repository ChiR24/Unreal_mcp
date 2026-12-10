// Copyright (c) 2025 EngineWire Contributors
// The request, the optics of text seen in the world (Slate draws a font of N points N * 96 / 72 units tall; how many
// pixels a centimetre fills is the engine's projection, FOptics), and what a widget holds.
#include "Domains/WidgetAuthoring/Audit/McpWidgetAudit.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/WidgetAuthoring/Diegetic/McpDiegetic.h"
#include "Domains/WidgetAuthoring/Styling/McpWidgetStyleText.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Algo/Find.h"
#include "Blueprint/UserWidget.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/LocalPlayer.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "HAL/IConsoleManager.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Engine/UserInterfaceSettings.h"
#include "WidgetBlueprint.h"

namespace McpDiegetic {
namespace {
constexpr double SlateUnitsPerPoint = 96.0 / 72.0;

bool ReadVector(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, FVector &Out, FString &OutWhy) {
  const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
  if (!Payload->TryGetArrayField(Field, Values)) {
    return true;
  }
  if (Values->Num() != 3) {
    OutWhy = FString::Printf(TEXT("%s takes three numbers"), Field);
    return false;
  }
  double Xyz[3];
  for (int32 Index = 0; Index < 3; ++Index) {
    if (!(*Values)[Index].IsValid() || !(*Values)[Index]->TryGetNumber(Xyz[Index])) {
      OutWhy = FString::Printf(TEXT("%s takes three numbers"), Field);
      return false;
    }
  }
  Out = FVector(Xyz[0], Xyz[1], Xyz[2]);
  return true;
}

// A text the world can be seen through: on no opaque border or button, with no outline and no shadow.
bool Backed(const UTextBlock &Text) {
  const FSlateFontInfo Font = McpTextBlockFont(&Text);
#if MCP_HAS_TEXT_BLOCK_ACCESSORS
  const FLinearColor Shadow = Text.GetShadowColorAndOpacity();
  const FVector2D ShadowOffset = Text.GetShadowOffset();
#else
  const FLinearColor Shadow = Text.ShadowColorAndOpacity;
  const FVector2D ShadowOffset = Text.ShadowOffset;
#endif
  if (Font.OutlineSettings.OutlineSize > 0 || (Shadow.A > 0.01f && !ShadowOffset.IsNearlyZero())) {
    return true;
  }
  for (const UWidget *At = Text.GetParent(); At; At = At->GetParent()) {
    const UBorder *Border = Cast<UBorder>(At);
    if (Cast<UButton>(At) || (Border && MCP_UBORDER_GET_BRUSH_COLOR(Border).A >= 0.99f && Border->Background.DrawAs != ESlateBrushDrawType::NoDrawType)) {
      return true;
    }
  }
  return false;
}
} // namespace

const TCHAR *FacingName(EFacing Facing) { return Facing == EFacing::Fixed ? TEXT("fixed") : Facing == EFacing::Yaw ? TEXT("camera_yaw") : TEXT("camera"); }

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  Out = FSpec();
  Out.Component = GetJsonStringField(Payload, TEXT("componentName"), Out.Component);
  Out.AttachTo = GetJsonStringField(Payload, TEXT("attachTo"));
  if (Out.Component.IsEmpty() || !FName(*Out.Component).IsValidXName(INVALID_OBJECTNAME_CHARACTERS)) {
    OutWhy = FString::Printf(TEXT("componentName '%s' is not a component name"), *Out.Component);
    return false;
  }
  const FString Facing = GetJsonStringField(Payload, TEXT("facing"), TEXT("camera_yaw"));
  const TPair<const TCHAR *, EFacing> Facings[] = {{TEXT("fixed"), EFacing::Fixed}, {TEXT("camera_yaw"), EFacing::Yaw}, {TEXT("camera"), EFacing::Full}};
  const TPair<const TCHAR *, EFacing> *Found = Algo::FindByPredicate(Facings, [&Facing](const TPair<const TCHAR *, EFacing> &F) { return Facing == F.Key; });
  if (!Found) {
    OutWhy = FString::Printf(TEXT("facing '%s' is not fixed, camera_yaw or camera"), *Facing);
    return false;
  }
  const FString Space = GetJsonStringField(Payload, TEXT("space"), TEXT("world"));
  Out.bScreen = Space == TEXT("screen");
  if (!Out.bScreen && Space != TEXT("world")) {
    OutWhy = FString::Printf(TEXT("space '%s' is not world or screen"), *Space);
    return false;
  }
  // A panel on the screen faces it and keeps its size: what turns or sizes one in the world would be dropped unsaid.
  for (const TCHAR *Field : {TEXT("facing"), TEXT("rotation"), TEXT("maxWidth"), TEXT("fieldOfView"), TEXT("cameraAspectRatio"), TEXT("cameraBlueprintPath")}) {
    if (Out.bScreen && Payload->HasField(Field)) {
      OutWhy = FString::Printf(TEXT("%s turns or sizes a panel in the world; space screen draws it on the screen at its draw size, facing the player"), Field);
      return false;
    }
  }
  Out.Facing = Out.bScreen ? EFacing::Fixed : Found->Value;
  FVector Turn(0, 0, 0);
  if (!ReadVector(Payload, TEXT("offset"), Out.Offset, OutWhy) || !ReadVector(Payload, TEXT("rotation"), Turn, OutWhy)) {
    return false;
  }
  Out.Rotation = FRotator(Turn.X, Turn.Y, Turn.Z);
  const struct {
    const TCHAR *Field;
    double *Value, Min, Max;
  } Numbers[] = {{TEXT("readDistance"), &Out.ReadDistance, 50, 100000}, {TEXT("fadeBand"), &Out.FadeBand, 0.01, 4},  {TEXT("minTextPixels"), &Out.MinTextPixels, 6, 200},
                 {TEXT("maxWidth"), &Out.MaxWidth, 1, 100000}};
  Out.CameraBlueprint = GetJsonStringField(Payload, TEXT("cameraBlueprintPath"));
  Out.Fov = GetJsonNumberField(Payload, TEXT("fieldOfView"), 0);
  Out.Aspect = GetJsonNumberField(Payload, TEXT("cameraAspectRatio"), 0);
  if ((Out.Fov != 0 && (Out.Fov < 5 || Out.Fov > 170)) || (Out.Aspect != 0 && (Out.Aspect < 0.2 || Out.Aspect > 6))) {
    OutWhy = TEXT("fieldOfView takes 5 to 170 degrees, cameraAspectRatio 0.2 to 6");
    return false;
  }
  for (const auto &N : Numbers) {
    *N.Value = GetJsonNumberField(Payload, N.Field, *N.Value);
    if (!FMath::IsFinite(*N.Value) || *N.Value < N.Min || *N.Value > N.Max) {
      OutWhy = FString::Printf(TEXT("%s %g is outside [%g, %g]"), N.Field, *N.Value, N.Min, N.Max);
      return false;
    }
  }
  const TArray<TSharedPtr<FJsonValue>> *Sizes = nullptr;
  const TArray<TSharedPtr<FJsonValue>> *Draw = nullptr;
  Payload->TryGetArrayField(TEXT("resolutions"), Sizes);
  if (!McpWidgetAudit::ParseSizes(Sizes, TEXT("resolutions"), Out.Resolutions, OutWhy)) {
    return false;
  }
  if (!Sizes) {
    Out.Resolutions = {FIntPoint(1920, 1080), FIntPoint(1280, 720)};
  }
  if (Payload->TryGetArrayField(TEXT("drawSize"), Draw)) {
    Out.DrawSize = Draw->Num() == 2 ? FIntPoint(FMath::RoundToInt32((*Draw)[0]->AsNumber()), FMath::RoundToInt32((*Draw)[1]->AsNumber())) : FIntPoint::ZeroValue;
    if (Out.DrawSize.X < 8 || Out.DrawSize.Y < 8 || Out.DrawSize.X > 4096 || Out.DrawSize.Y > 4096) {
      OutWhy = TEXT("drawSize takes [width, height], each 8 to 4096 Slate units");
      return false;
    }
  }
  return true;
}

double FOptics::PixelsPerCm(double Distance, FIntPoint Screen) const {
  const double Tan = FMath::Tan(FMath::DegreesToRadians(Fov) * 0.5);
  const bool bX = Constraint == AspectRatio_MaintainXFOV || (Constraint == AspectRatio_MajorAxisFOV && Screen.X > Screen.Y);
  return bX ? Screen.X / (2.0 * Distance * Tan) : Screen.Y * (bLegacyY ? 1.0 : Aspect) / (2.0 * Distance * Tan);
}

bool ReadOptics(const FSpec &Spec, FOptics &Out, FString &OutWhy) {
  Out = FOptics();
  Out.Constraint = static_cast<uint8>(GetDefault<ULocalPlayer>()->AspectRatioAxisConstraint.GetValue());
  const IConsoleVariable *Legacy = IConsoleManager::Get().FindConsoleVariable(TEXT("r.UseLegacyMaintainYFOVViewMatrix"));
  Out.bLegacyY = Legacy && Legacy->GetBool();
  const APlayerCameraManager *Manager = GetDefault<APlayerCameraManager>();
  Out.Fov = Manager->DefaultFOV;
  Out.Aspect = Manager->DefaultAspectRatio;
  if (!Spec.CameraBlueprint.IsEmpty()) {
    FString Normalized;
    const UBlueprint *Pawn = LoadBlueprintAsset(Spec.CameraBlueprint, Normalized, OutWhy);
    const UCameraComponent *Camera = nullptr;
    for (const USCS_Node *Node : Pawn && Pawn->SimpleConstructionScript ? Pawn->SimpleConstructionScript->GetAllNodes() : TArray<USCS_Node *>()) {
      Camera = Camera ? Camera : Cast<UCameraComponent>(Node->ComponentTemplate);
    }
    const AActor *Defaults = Pawn && Pawn->GeneratedClass ? Cast<AActor>(Pawn->GeneratedClass->GetDefaultObject()) : nullptr;
    Camera = Camera ? Camera : Defaults ? Defaults->FindComponentByClass<UCameraComponent>() : nullptr;
    if (!Camera) {
      OutWhy = FString::Printf(TEXT("cameraBlueprintPath: %s has no camera component"), *Spec.CameraBlueprint);
      return false;
    }
    Out.Fov = Camera->FieldOfView;
    Out.Aspect = Camera->AspectRatio;
    // The camera's own constraint, where it overrides the local player's (by name: not every engine version has it).
    const FBoolProperty *Override = CastField<FBoolProperty>(UCameraComponent::StaticClass()->FindPropertyByName(TEXT("bOverrideAspectRatioAxisConstraint")));
    const FByteProperty *Axis = CastField<FByteProperty>(UCameraComponent::StaticClass()->FindPropertyByName(TEXT("AspectRatioAxisConstraint")));
    Out.Constraint = Override && Axis && Override->GetPropertyValue_InContainer(Camera) ? Axis->GetPropertyValue_InContainer(Camera) : Out.Constraint;
  }
  Out.Fov = Spec.Fov > 0 ? Spec.Fov : Out.Fov;
  Out.Aspect = Spec.Aspect > 0 ? Spec.Aspect : Out.Aspect;
  return true;
}

double TextPixels(double Points, double Scale, double Distance, const FOptics &Optics, FIntPoint Screen) {
  return Points * SlateUnitsPerPoint * Scale * Optics.PixelsPerCm(Distance, Screen);
}
double ScaleFor(double Points, double Pixels, double Distance, const FOptics &Optics, FIntPoint Screen) { return Pixels / TextPixels(Points, 1.0, Distance, Optics, Screen); }
double LegibleTo(double Points, double Scale, double Pixels, const FOptics &Optics, FIntPoint Screen) { return TextPixels(Points, Scale, 1.0, Optics, Screen) / Pixels; }
double DpiScale(FIntPoint Screen) { return GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(Screen); }
double ScreenTextPixels(double Points, FIntPoint Screen) { return Points * SlateUnitsPerPoint * DpiScale(Screen); }

FTextScan ReadTexts(const UWidgetBlueprint &Widget) {
  FTextScan Out;
  TArray<UWidget *> All;
  if (Widget.WidgetTree) {
    Widget.WidgetTree->GetAllWidgets(All);
  }
  for (const UWidget *Each : All) {
    const UTextBlock *Text = Cast<UTextBlock>(Each);
    bool bShown = Text && !Text->GetText().IsEmptyOrWhitespace();
    for (const UWidget *At = Text; bShown && At; At = At->GetParent()) {
      bShown = At->GetVisibility() != ESlateVisibility::Collapsed && At->GetVisibility() != ESlateVisibility::Hidden;
    }
    if (!bShown) {
      continue;
    }
    ++Out.Texts;
    const double Points = McpTextBlockFont(Text).Size;
    if (Out.Smallest == 0 || Points < Out.Smallest) {
      Out.Smallest = Points;
      Out.SmallestName = Text->GetName();
    }
    if (!Backed(*Text)) {
      Out.Unbacked.Add(Text->GetName());
    }
  }
  return Out;
}

bool DesiredSize(UWidgetBlueprint &Widget, FIntPoint &Out, FString &OutWhy) {
  FVector2D Desired = FVector2D::ZeroVector;
  TArray<FColor> Pixels;
  // The drawing is laid out at 1920x1080; only the layout's desired size (in Slate units, before DPI) is kept.
  WidgetAuthoringHelpers::McpDrawWidget(&Widget, FIntPoint(1920, 1080), Pixels, OutWhy, [&Desired](UUserWidget &Live, float) { Desired = Live.GetDesiredSize(); });
  Out = FIntPoint(FMath::CeilToInt32(Desired.X), FMath::CeilToInt32(Desired.Y));
  if (Out.X < 8 || Out.Y < 8) {
    OutWhy = FString::Printf(TEXT("%s lays out at %dx%d Slate units, too small to show (a canvas child that is not auto-sized adds nothing): give drawSize"),
                             *Widget.GetName(), Out.X, Out.Y);
    return false;
  }
  return true;
}

FString Var(const FString &Component, const TCHAR *Name) { return Component + Name; }
FString Tag(const FString &Component) { return TEXT("Diegetic") + Component; }
} // namespace McpDiegetic
