// Copyright (c) 2025 EngineWire Contributors
// UI design systems (manage_blueprint compile_ui_theme, audit_ui_theme). A theme is a set of colour roles, a type scale
// and a spacing scale. The colours are solved in OKLCH (perceptual lightness, chroma, hue): each role keeps the hue
// and chroma asked of it and moves only its lightness, the least distance from where it was asked, until every pair
// that is drawn together meets its WCAG contrast (text on its backgrounds 4.5:1, or 7:1 for body text when it can be
// had; buttons and bars against the page 3:1), each colour mapped into sRGB by lowering its chroma. A theme that
// cannot be had names the pair that fails. The theme is kept as a Blueprint of variables (a colour per role, the type
// and spacing scales) that widgets can read, and is applied to Widget Blueprints: text to the type scale and its
// role's colour, buttons, panels and bars to theirs, slot padding to the spacing scale.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UBlueprint;
class UBorder;
class UEngineWireSubsystem;
class UButton;
struct FSlateBrush;
class UTextBlock;
class UWidget;
class UWidgetBlueprint;
namespace McpPlayTests {
struct FSpawn;
}

namespace McpUiTheme {
// The roles, in solving order (a role is solved against those before it).
enum class ERole : uint8 { Background, Surface, Text, TextMuted, Primary, PrimaryHover, PrimaryPressed, OnPrimary, Accent, Danger, Success, Warning, Count };
const TCHAR *RoleName(ERole Role);
constexpr int32 RoleCount = static_cast<int32>(ERole::Count);

struct FLch {
  double L = 0, C = 0, H = 0;
};

// Colour science: OKLab (Ottosson 2020) through OKLCH, sRGB gamut mapping by chroma, WCAG 2.x contrast of 8-bit sRGB.
FLch ToLch(const FColor &Srgb);
FColor ToSrgb(const FLch &Lch); // the chroma lowered until the colour is in sRGB, then rounded to 8 bits
double Contrast(const FColor &A, const FColor &B);
FString Hex(const FColor &Color);
bool ParseHex(const FString &Text, FColor &Out);

struct FSpec {
  FColor Primary = FColor(0x3B, 0x82, 0xF6);
  bool bAccent = false, bBackground = false;
  FColor Accent = FColor::Black, Background = FColor::Black;
  bool bDark = true;
  double MinContrast = 4.5, LargeContrast = 3.0, UiContrast = 3.0, BodyContrast = 7.0;
  double BaseFont = 18, Ratio = 1.25, MinFont = 12, Spacing = 8;
};

// A pair drawn together and the contrast it must have.
struct FPair {
  ERole Fore, Back;
  double Min = 0;
};
// Every pair a theme promises; the body pair asks BodyContrast only when MinContrast does not already exceed it.
TArray<FPair> Pairs(const FSpec &Spec, bool bBodyAchieved);

struct FTheme {
  FColor Colors[RoleCount];
  TArray<int32> TypeScale;  // Caption, Small, Body, Subtitle, Title, Headline, Display, in points
  TArray<double> SpacingScale;
  bool bBodyAchieved = false; // the text colour reaches BodyContrast on the background and the surface
  const FColor &operator[](ERole Role) const { return Colors[static_cast<int32>(Role)]; }
  FColor &operator[](ERole Role) { return Colors[static_cast<int32>(Role)]; }
};
const TCHAR *TypeName(int32 Step);

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
// Solves the theme; false with OutWhy naming the pair that cannot reach its contrast.
bool Solve(const FSpec &Spec, FTheme &Out, FString &OutWhy);
// The pairs that miss their contrast, as "Text on Surface 4.12 < 4.50".
TArray<FString> Misses(const FSpec &Spec, const FTheme &Theme);

// The theme's Blueprint: written (made if missing) and read back. The spec's contrast targets are kept with it.
UBlueprint *WriteAsset(UEngineWireSubsystem &Bridge, const FString &RequestId, const FString &Path, const FSpec &Spec, const FTheme &Theme, FString &OutWhy);
bool ReadAsset(const UBlueprint &Asset, FSpec &OutSpec, FTheme &OutTheme);

// A look drawn by art (a texture or material brush): its colours are the art's, so the theme leaves it as drawn, and a
// text on it is judged from the drawing (the render rule), not from the tree. A border that draws nothing (no draw
// type, or a clear colour) is a layout border the theme leaves alone.
bool DrawsArt(const FSlateBrush &Brush);
bool ButtonDrawsArt(const UButton &Button); // its rest, hover or pressed look
bool BorderDrawsNothing(const UBorder &Border);

// How a widget sits in the theme: the button it is in, the colours a text is drawn on (its button's three states, its
// opaque border's colour, else the theme's background; none when that is art), the type step nearest a size, and a
// text's colour role.
const UButton *ButtonOf(const UWidget &Widget);
TArray<FColor> BacksOf(const UWidget &Widget, const FTheme &Theme);
int32 SizeStep(double Points, const TArray<int32> &Scale);
ERole TextRole(const UTextBlock &Text, const FTheme &Theme);

// The theme applied to a Widget Blueprint's tree; counts of what changed go into Report.
void Apply(UWidgetBlueprint &Widget, const FTheme &Theme, const TSharedPtr<FJsonObject> &Report);

TSharedPtr<FJsonObject> ThemeJson(const FSpec &Spec, const FTheme &Theme);
// The Play test (keepPlayTest) of themed Widget Blueprints: each put on the player's screen (OutSpawns) and its texts,
// buttons and borders judged in the colours and sizes the theme gave them, as the running game draws them.
TArray<FString> PlayFacts(const TArray<UWidgetBlueprint *> &Widgets, TArray<McpPlayTests::FSpawn> &OutSpawns);
TSharedPtr<FJsonObject> Audit(const UBlueprint &Asset, const TArray<UWidgetBlueprint *> &Widgets, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
} // namespace McpUiTheme
