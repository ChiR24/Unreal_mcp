// Copyright (c) 2025 EngineWire Contributors
// A theme solved from a request: each colour role keeps its hue and chroma and moves its OKLCH lightness away from the
// colours it is drawn on, the least it must, until every pair meets its contrast; the type scale is a modular scale
// in whole points over a floor; the spacing scale is multiples of a unit. The Secondary family is the surface raised
// one step further off the page, moved back toward it until Text holds on its three states.
#include "Domains/WidgetAuthoring/Theme/McpUiTheme.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"

namespace McpUiTheme {
namespace {
const TCHAR *const Names[] = {TEXT("Background"), TEXT("Surface"), TEXT("Text"), TEXT("TextMuted"), TEXT("Primary"), TEXT("PrimaryHover"),
                              TEXT("PrimaryPressed"), TEXT("OnPrimary"), TEXT("Secondary"), TEXT("SecondaryHover"), TEXT("SecondaryPressed"),
                              TEXT("Accent"), TEXT("Danger"), TEXT("Success"), TEXT("Warning")};
static_assert(UE_ARRAY_COUNT(Names) == RoleCount, "a name per role");
const TCHAR *const Types[] = {TEXT("Caption"), TEXT("Small"), TEXT("Body"), TEXT("Subtitle"), TEXT("Title"), TEXT("Headline"), TEXT("Display")};
constexpr double Step = 0.0025; // lightness step of the search
constexpr double StateShift = 0.05;
double Lift(const FSpec &S) { return S.bDark ? 0.06 : -0.035; } // a surface's step off what it lies on

using FAgainst = TArray<TPair<FColor, double>>;

// The colour nearest Want along Dir (+1 lighter, -1 darker) that meets every contrast in Against.
bool Fit(const FLch &Want, double Dir, const FAgainst &Against, FColor &Out) {
  for (int32 K = 0; K <= 400; ++K) {
    const FLch At{Want.L + Dir * Step * K, Want.C, Want.H};
    if (At.L < 0.0 || At.L > 1.0) {
      break;
    }
    const FColor C = ToSrgb(At);
    if (Against.FindByPredicate([&C](const TPair<FColor, double> &A) { return Contrast(C, A.Key) < A.Value; }) == nullptr) {
      Out = C;
      return true;
    }
  }
  return false;
}

double Worst(const FColor &C, std::initializer_list<FColor> Others) {
  double Out = 21.0;
  for (const FColor &O : Others) {
    Out = FMath::Min(Out, Contrast(C, O));
  }
  return Out;
}
} // namespace

const TCHAR *RoleName(ERole Role) { return Names[static_cast<int32>(Role)]; }
const TCHAR *TypeName(int32 Index) { return Index >= 0 && Index < UE_ARRAY_COUNT(Types) ? Types[Index] : TEXT("?"); }

TArray<FPair> Pairs(const FSpec &S, bool bBody) {
  const double Body = bBody ? FMath::Max(S.BodyContrast, S.MinContrast) : S.MinContrast;
  TArray<FPair> Out = {{ERole::Text, ERole::Background, Body}, {ERole::Text, ERole::Surface, Body},
                       {ERole::OnPrimary, ERole::Primary, S.MinContrast}, {ERole::OnPrimary, ERole::PrimaryHover, S.MinContrast},
                       {ERole::OnPrimary, ERole::PrimaryPressed, S.MinContrast}, {ERole::Primary, ERole::Background, S.UiContrast},
                       {ERole::Primary, ERole::Surface, S.UiContrast}, {ERole::PrimaryHover, ERole::Background, S.UiContrast},
                       {ERole::PrimaryPressed, ERole::Background, S.UiContrast}, {ERole::Text, ERole::Secondary, S.MinContrast},
                       {ERole::Text, ERole::SecondaryHover, S.MinContrast}, {ERole::Text, ERole::SecondaryPressed, S.MinContrast}};
  for (const ERole Role : {ERole::TextMuted, ERole::Accent, ERole::Danger, ERole::Success, ERole::Warning}) {
    Out.Append({{Role, ERole::Background, S.MinContrast}, {Role, ERole::Surface, S.MinContrast}});
  }
  return Out;
}

TArray<FString> Misses(const FSpec &Spec, const FTheme &T) {
  TArray<FString> Out;
  for (const FPair &P : Pairs(Spec, T.bBodyAchieved)) {
    const double Ratio = Contrast(T[P.Fore], T[P.Back]);
    if (Ratio + 1e-9 < P.Min) {
      Out.Add(FString::Printf(TEXT("%s on %s %.2f < %.2f"), RoleName(P.Fore), RoleName(P.Back), Ratio, P.Min));
    }
  }
  return Out;
}

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  Out = FSpec();
  const TPair<const TCHAR *, FColor *> Colors[] = {{TEXT("primaryColor"), &Out.Primary}, {TEXT("accentColor"), &Out.Accent}, {TEXT("backgroundColor"), &Out.Background}};
  for (const TPair<const TCHAR *, FColor *> &Each : Colors) {
    const FString Text = GetJsonStringField(Payload, Each.Key);
    if (!Text.IsEmpty() && !ParseHex(Text, *Each.Value)) {
      OutWhy = FString::Printf(TEXT("%s '%s' is not a colour #RRGGBB"), Each.Key, *Text);
      return false;
    }
  }
  // An empty colour is left out, as if not sent (it would otherwise be solved against black).
  Out.bAccent = !GetJsonStringField(Payload, TEXT("accentColor")).IsEmpty();
  Out.bBackground = !GetJsonStringField(Payload, TEXT("backgroundColor")).IsEmpty();
  // A background is dark when white text stands further off it than black: text is searched on that side, the one
  // where the most contrast lies (a lightness cut such as L < 0.6 leaves mid tones where only the other side passes).
  Out.bDark = Out.bBackground ? Contrast(FColor::White, Out.Background) >= Contrast(FColor::Black, Out.Background)
                              : GetJsonStringField(Payload, TEXT("mode"), TEXT("dark")) != TEXT("light");
  const struct {
    const TCHAR *Field;
    double *Value, Min, Max;
  } Numbers[] = {{TEXT("minContrast"), &Out.MinContrast, 3, 21}, {TEXT("bodyContrast"), &Out.BodyContrast, 3, 21}, {TEXT("uiContrast"), &Out.UiContrast, 1.5, 21},
                 {TEXT("baseFontSize"), &Out.BaseFont, 6, 96},    {TEXT("scaleRatio"), &Out.Ratio, 1.05, 2},         {TEXT("minFontSize"), &Out.MinFont, 6, 48},
                 {TEXT("spacingUnit"), &Out.Spacing, 1, 64}};
  for (const auto &N : Numbers) {
    *N.Value = GetJsonNumberField(Payload, N.Field, *N.Value);
    if (!FMath::IsFinite(*N.Value) || *N.Value < N.Min || *N.Value > N.Max) {
      OutWhy = FString::Printf(TEXT("%s %g is outside [%g, %g]"), N.Field, *N.Value, N.Min, N.Max);
      return false;
    }
  }
  return true;
}

bool Solve(const FSpec &S, FTheme &T, FString &OutWhy) {
  const FLch P = ToLch(S.Primary);
  const double Away = S.bDark ? 1.0 : -1.0;
  T[ERole::Background] = S.bBackground ? S.Background : ToSrgb(S.bDark ? FLch{0.17, 0.015, P.H} : FLch{0.985, 0.005, P.H});
  const FLch Bg = ToLch(T[ERole::Background]);
  T[ERole::Surface] = ToSrgb({Bg.L + Lift(S), Bg.C * 1.2, Bg.H});
  const FColor Back = T[ERole::Background], Surface = T[ERole::Surface];
  const FLch TextWant{S.bDark ? 0.96 : 0.18, 0.012, P.H};
  T.bBodyAchieved = S.BodyContrast > S.MinContrast && Fit(TextWant, Away, {{Back, S.BodyContrast}, {Surface, S.BodyContrast}}, T[ERole::Text]);
  const auto Need = [&](bool bOk, const TCHAR *Role, double Min) {
    OutWhy = bOk ? OutWhy : FString::Printf(TEXT("%s cannot reach %.2f:1 on the background %s and the surface %s: give another backgroundColor or a lower contrast"),
                                            Role, Min, *Hex(Back), *Hex(Surface));
    return bOk;
  };
  if (!T.bBodyAchieved && !Need(Fit(TextWant, Away, {{Back, S.MinContrast}, {Surface, S.MinContrast}}, T[ERole::Text]), TEXT("Text"), S.MinContrast)) {
    return false;
  }
  if (!Need(Fit({S.bDark ? 0.74 : 0.48, 0.02, P.H}, Away, {{Back, S.MinContrast}, {Surface, S.MinContrast}}, T[ERole::TextMuted]), TEXT("TextMuted"), S.MinContrast)) {
    return false;
  }
  // The primary family: on the page at UiContrast, its label at MinContrast on all three states.
  const FColor Light = ToSrgb({0.985, 0.005, P.H}), Dark = ToSrgb({0.16, 0.01, P.H});
  bool bFamily = false;
  FColor Start;
  if (!Need(Fit(P, Away, {{Back, S.UiContrast}, {Surface, S.UiContrast}}, Start), TEXT("Primary"), S.UiContrast)) {
    return false;
  }
  const FLch From = ToLch(Start);
  for (int32 K = 0; K <= 400 && !bFamily; ++K) {
    for (const double Dir : {-1.0, 1.0}) {
      const FLch At{From.L + Dir * Step * K, From.C, From.H};
      const FColor Base = ToSrgb(At), Hover = ToSrgb({At.L + Away * StateShift, At.C, At.H}), Pressed = ToSrgb({At.L - Away * StateShift, At.C, At.H});
      const bool bPage = Worst(Base, {Back, Surface}) >= S.UiContrast && Worst(Hover, {Back}) >= S.UiContrast && Worst(Pressed, {Back}) >= S.UiContrast;
      const FColor Label = Worst(Light, {Base, Hover, Pressed}) >= Worst(Dark, {Base, Hover, Pressed}) ? Light : Dark;
      if (!bFamily && bPage && Worst(Label, {Base, Hover, Pressed}) >= S.MinContrast) {
        T[ERole::Primary] = Base, T[ERole::PrimaryHover] = Hover, T[ERole::PrimaryPressed] = Pressed, T[ERole::OnPrimary] = Label;
        bFamily = true;
      }
    }
  }
  if (!bFamily) {
    OutWhy = FString::Printf(TEXT("no lightness of the primary colour %s stands %.2f:1 off the background and the surface and still holds a %.2f:1 label in all three states"),
                             *Hex(S.Primary), S.UiContrast, S.MinContrast);
    return false;
  }
  if (!SolveSecondary(S, T, OutWhy)) {
    return false;
  }
  const FLch AccentWant = S.bAccent ? ToLch(S.Accent) : FLch{P.L, FMath::Max(P.C, 0.1), FMath::Fmod(P.H + 180.0, 360.0)};
  const TPair<ERole, FLch> Status[] = {{ERole::Accent, AccentWant}, {ERole::Danger, FLch{S.bDark ? 0.7 : 0.52, 0.17, 27}}, {ERole::Success, FLch{S.bDark ? 0.72 : 0.5, 0.15, 150}},
                                       {ERole::Warning, FLch{S.bDark ? 0.8 : 0.55, 0.14, 85}}};
  for (const TPair<ERole, FLch> &Each : Status) {
    if (!Need(Fit(Each.Value, Away, {{Back, S.MinContrast}, {Surface, S.MinContrast}}, T[Each.Key]), RoleName(Each.Key), S.MinContrast)) {
      return false;
    }
  }
  T.TypeScale.Reset();
  for (int32 K = -2; K <= 4; ++K) {
    const int32 Size = FMath::Max(FMath::RoundToInt32(S.BaseFont * FMath::Pow(S.Ratio, K)), FMath::CeilToInt32(S.MinFont));
    T.TypeScale.Add(T.TypeScale.Num() > 0 ? FMath::Max(Size, T.TypeScale.Last() + 1) : Size);
  }
  T.SpacingScale.Reset();
  for (const double M : {0.0, 0.5, 1.0, 1.5, 2.0, 3.0, 4.0, 6.0, 8.0}) {
    T.SpacingScale.Add(S.Spacing * M);
  }
  const TArray<FString> Missed = Misses(S, T);
  OutWhy = Missed.Num() > 0 ? FString::Join(Missed, TEXT("; ")) : FString();
  return Missed.Num() == 0;
}

bool SolveSecondary(const FSpec &S, FTheme &T, FString &OutWhy) {
  const double Away = S.bDark ? 1.0 : -1.0;
  const FLch Raised = ToLch(T[ERole::Surface]);
  const FColor Text = T[ERole::Text];
  // Hover steps off the page as the primary's does, pressed back toward it; the three move back toward the page together
  // until Text reads on all of them.
  for (int32 K = 0; K <= 400; ++K) {
    const double L = Raised.L + Lift(S) - Away * Step * K;
    if (FMath::Min(L, L - Away * StateShift) < 0.0 || FMath::Max(L, L + Away * StateShift) > 1.0) {
      continue;
    }
    const FColor Base = ToSrgb({L, Raised.C, Raised.H}), Hover = ToSrgb({L + Away * StateShift, Raised.C, Raised.H}), Pressed = ToSrgb({L - Away * StateShift, Raised.C, Raised.H});
    if (Worst(Text, {Base, Hover, Pressed}) >= S.MinContrast) {
      T[ERole::Secondary] = Base, T[ERole::SecondaryHover] = Hover, T[ERole::SecondaryPressed] = Pressed;
      return true;
    }
  }
  OutWhy = FString::Printf(TEXT("no secondary button near the surface %s holds the text %s at %.2f:1 in all three states"), *Hex(T[ERole::Surface]), *Hex(Text), S.MinContrast);
  return false;
}
} // namespace McpUiTheme
