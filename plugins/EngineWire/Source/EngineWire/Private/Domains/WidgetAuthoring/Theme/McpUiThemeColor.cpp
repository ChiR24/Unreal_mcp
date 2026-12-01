// Copyright (c) 2025 EngineWire Contributors
// OKLab and OKLCH (Ottosson 2020), sRGB gamut mapping by chroma at fixed lightness and hue (as CSS Color 4 maps), and
// the WCAG 2.x contrast of two 8-bit sRGB colours.
#include "Domains/WidgetAuthoring/Audit/McpWidgetAudit.h"
#include "Domains/WidgetAuthoring/Theme/McpUiTheme.h"

#include <cmath>

namespace McpUiTheme {
namespace {
double Decode(double V) { return V <= 0.04045 ? V / 12.92 : FMath::Pow((V + 0.055) / 1.055, 2.4); }
double Encode(double V) { return V <= 0.0031308 ? V * 12.92 : 1.055 * FMath::Pow(V, 1.0 / 2.4) - 0.055; }

// OKLCH to linear sRGB, unclamped.
FVector LinearOf(const FLch &C) {
  const double A = C.C * FMath::Cos(FMath::DegreesToRadians(C.H)), B = C.C * FMath::Sin(FMath::DegreesToRadians(C.H));
  const double L_ = C.L + 0.3963377774 * A + 0.2158037573 * B;
  const double M_ = C.L - 0.1055613458 * A - 0.0638541728 * B;
  const double S_ = C.L - 0.0894841775 * A - 1.2914855480 * B;
  const double L = L_ * L_ * L_, M = M_ * M_ * M_, S = S_ * S_ * S_;
  return FVector(4.0767416621 * L - 3.3077115913 * M + 0.2309699292 * S, -1.2684380046 * L + 2.6097574011 * M - 0.3413193965 * S,
                 -0.0041960863 * L - 0.7034186147 * M + 1.7076147010 * S);
}

bool InGamut(const FVector &V) {
  constexpr double Eps = 1e-7;
  return V.X >= -Eps && V.X <= 1 + Eps && V.Y >= -Eps && V.Y <= 1 + Eps && V.Z >= -Eps && V.Z <= 1 + Eps;
}

uint8 Byte(double Linear) { return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Encode(FMath::Clamp(Linear, 0.0, 1.0)) * 255.0), 0, 255)); }
} // namespace

FLch ToLch(const FColor &Srgb) {
  const double R = Decode(Srgb.R / 255.0), G = Decode(Srgb.G / 255.0), B = Decode(Srgb.B / 255.0);
  const double L = std::cbrt(0.4122214708 * R + 0.5363325363 * G + 0.0514459929 * B);
  const double M = std::cbrt(0.2119034982 * R + 0.6806995451 * G + 0.1073969566 * B);
  const double S = std::cbrt(0.0883024619 * R + 0.2817188376 * G + 0.6299787005 * B);
  const double OkL = 0.2104542553 * L + 0.7936177850 * M - 0.0040720468 * S;
  const double A = 1.9779984951 * L - 2.4285922050 * M + 0.4505937099 * S;
  const double Bb = 0.0259040371 * L + 0.7827717662 * M - 0.8086757660 * S;
  FLch Out;
  Out.L = OkL;
  Out.C = FMath::Sqrt(A * A + Bb * Bb);
  Out.H = Out.C < 1e-9 ? 0.0 : FMath::Fmod(FMath::RadiansToDegrees(FMath::Atan2(Bb, A)) + 360.0, 360.0);
  return Out;
}

FColor ToSrgb(const FLch &In) {
  FLch C = In;
  C.L = FMath::Clamp(C.L, 0.0, 1.0);
  if (!InGamut(LinearOf(C))) {
    double Lo = 0, Hi = C.C;
    for (int32 K = 0; K < 40; ++K) {
      const double Mid = 0.5 * (Lo + Hi);
      C.C = Mid;
      (InGamut(LinearOf(C)) ? Lo : Hi) = Mid;
    }
    C.C = Lo;
  }
  const FVector V = LinearOf(C);
  return FColor(Byte(V.X), Byte(V.Y), Byte(V.Z), 255);
}

double Contrast(const FColor &A, const FColor &B) { return McpWidgetAudit::ContrastRatio(A, B); }

FString Hex(const FColor &Color) { return FString::Printf(TEXT("#%02X%02X%02X"), Color.R, Color.G, Color.B); }

bool ParseHex(const FString &Text, FColor &Out) {
  FString Digits = Text.TrimStartAndEnd();
  Digits.RemoveFromStart(TEXT("#"));
  if (Digits.Len() != 6) {
    return false;
  }
  for (const TCHAR Ch : Digits) {
    if (!FChar::IsHexDigit(Ch)) {
      return false;
    }
  }
  Out = FColor::FromHex(Digits);
  Out.A = 255;
  return true;
}
} // namespace McpUiTheme
