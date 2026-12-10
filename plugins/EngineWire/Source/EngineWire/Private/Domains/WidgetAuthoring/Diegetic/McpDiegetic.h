// Copyright (c) 2025 EngineWire Contributors
// Diegetic HUDs (manage_blueprint compile_diegetic_hud, audit_diegetic_hud): a Widget Blueprint shown in the world on an
// Actor Blueprint, as a world-space Widget Component (a health bar over an enemy, a counter on a weapon, a terminal's
// screen). Its size is solved from how it will be seen: the component is scaled so the smallest text in the widget is
// at least MinTextPixels tall on screen (its em, font size in pixels) at ReadDistance on every screen asked, seen as the
// engine projects it (the camera's field of view, and its aspect ratio where the project keeps the vertical field of
// view); a panel that would have to grow past MaxWidth for that is refused. Each frame
// it fades out between ReadDistance and FadeDistance (unreadable text is not shown) and, unless fixed, turns to face the
// player's camera, about the vertical axis or fully. Written as plain Blueprint nodes from a recipe. With space screen it
// is drawn on the screen instead, over the point, at its draw size scaled as the game's widgets are (the project's DPI
// curve): a name tag that keeps its size however far its actor is, faded out past ReadDistance as the world one is.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UBlueprint;
class UWidgetBlueprint;
class UWorld;

namespace McpDiegetic {
enum class EFacing : uint8 { Fixed, Yaw, Full };

struct FSpec {
  FString Component = TEXT("DiegeticHUD");
  FString AttachTo; // a component of the Blueprint; empty: its root
  FVector Offset = FVector(0, 0, 120);
  FRotator Rotation = FRotator::ZeroRotator; // Fixed only
  EFacing Facing = EFacing::Yaw;
  double ReadDistance = 1500, FadeBand = 0.25, MinTextPixels = 18, MaxWidth = 500;
  double Fov = 0, Aspect = 0;  // 0: the camera's own (cameraBlueprintPath), else the player camera manager's defaults
  FString CameraBlueprint;     // the player's pawn, whose camera component sees the HUD
  TArray<FIntPoint> Resolutions; // the narrowest sets the size
  FIntPoint DrawSize = FIntPoint::ZeroValue; // zero: the widget's own desired size
  bool bScreen = false; // space screen: drawn on the screen, its bottom centre on the point; never turned or scaled
};

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
const TCHAR *FacingName(EFacing Facing);

// How the engine projects the player's view (FMinimalViewInfo): Fov is horizontal at the camera's Aspect ratio. Keeping
// the horizontal field of view (or the major axis, on a wide screen) a length L at distance D fills
// L * Width / (2 D tan(Fov / 2)) pixels; keeping the vertical one, L * Height * Aspect / (2 D tan(Fov / 2)) (the legacy
// matrix: L * Height / (2 D tan(Fov / 2))).
struct FOptics {
  double Fov = 90, Aspect = 4.0 / 3.0;
  uint8 Constraint = 0; // EAspectRatioAxisConstraint
  bool bLegacyY = false;
  double PixelsPerCm(double Distance, FIntPoint Screen) const;
};
// The project's constraint, and Spec's camera: its field of view and aspect ratio given, else the camera component of
// CameraBlueprint, else the player camera manager's defaults. False with OutWhy when CameraBlueprint has no camera.
bool ReadOptics(const FSpec &Spec, FOptics &Out, FString &OutWhy);
// The em height in screen pixels of text of Points at Distance, drawn at Scale cm per Slate unit, on Screen.
double TextPixels(double Points, double Scale, double Distance, const FOptics &Optics, FIntPoint Screen);
// The scale (cm per Slate unit) that puts Points text at Pixels at Distance; and the farthest it stays that tall.
double ScaleFor(double Points, double Pixels, double Distance, const FOptics &Optics, FIntPoint Screen);
double LegibleTo(double Points, double Scale, double Pixels, const FOptics &Optics, FIntPoint Screen);
// On the screen: the game layer that draws screen-space widgets applies the viewport's DPI scale (the project's DPI
// curve at that size), so text of Points is Points * 96 / 72 * DpiScale pixels tall at any distance.
double DpiScale(FIntPoint Screen);
double ScreenTextPixels(double Points, FIntPoint Screen);

// What a widget holds: its smallest visible text (0 when none), and the texts that stand on nothing opaque and carry
// neither outline nor shadow (the world behind them is unknown).
struct FTextScan {
  double Smallest = 0;
  FString SmallestName;
  int32 Texts = 0;
  TArray<FString> Unbacked;
};
FTextScan ReadTexts(const UWidgetBlueprint &Widget);
// The widget's desired size in Slate units, laid out offscreen; false with OutWhy when it cannot be.
bool DesiredSize(UWidgetBlueprint &Widget, FIntPoint &Out, FString &OutWhy);

// The variables the recipe and the audit share, named for the component (a Blueprint may carry several).
FString Var(const FString &Component, const TCHAR *Name);
FString Tag(const FString &Component);
TSharedPtr<FJsonObject> Recipe(const FSpec &Spec, const FOptics &Optics, double Scale);

// compile: the Widget Component written onto the Blueprint's construction script.
bool WriteComponent(UBlueprint &Actor, UWidgetBlueprint &Widget, const FSpec &Spec, FIntPoint DrawSize, double Scale, FString &OutWhy);
// The Play test facts (keepPlayTest) for every placed actor of the class, seen from the level's one Player Start.
TArray<FString> PlayFacts(UWorld &World, const UClass &Class, const FSpec &Spec);
TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Actor, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
} // namespace McpDiegetic
