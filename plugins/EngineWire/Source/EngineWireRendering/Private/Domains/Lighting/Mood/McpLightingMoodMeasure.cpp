// Copyright (c) 2025 EngineWire Contributors
// The frame, measured. Exposure: the view is rendered to the final display image, its sRGB values linearized and the
// log-average of their luminance taken (Reinhard's key of a scene); the manual exposure bias is solved by the secant
// method on log2 of that average, kept inside a bracket once the target is crossed. Ratio: the view is rendered in
// scene-linear HDR twice, once lit by the key alone (the Sky Light off) and once by the fill alone (the sun and moon
// moved to a lighting channel nothing is in, so they still light the sky the Sky Light captures but no surface), and
// (key + fill) / fill is taken per lit pixel. Neither the Sky Light's intensity, the lights' channels nor the exposure
// changes what the real-time sky capture sees, so none needs the sky captured again. Colour temperature by McCamy's formula from CIE xy.
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Domains/Inspect/View/McpInspectViewIds.h"
#include "Domains/Lighting/McpLightingCapture.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "EditorViewportClient.h"
#include "HAL/IConsoleManager.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"

namespace McpLightingMood {
namespace {
constexpr double Floor = 1e-5;     // the log-average's floor: black pixels do not drag it to minus infinity

double Linear(float Encoded) {
  const double C = FMath::Clamp(Encoded, 0.f, 1.f);
  return C <= 0.04045 ? C / 12.92 : FMath::Pow((C + 0.055) / 1.055, 2.4);
}
double Luminance(const FLinearColor &C) { return 0.2126 * C.R + 0.7152 * C.G + 0.0722 * C.B; }

// The final frame through a steady capture, so the exposure volume applies (McpLightingCapture.h).
TArray<FLinearColor> Capture(UWorld &World, const FView &View, ESceneCaptureSource Source) {
  return Source == SCS_FinalColorLDR ? McpLightingCapture::Steady(World, View.Location, View.Rotation, View.Fov, View.Size, Source)
                                     : McpInspectHandlers::McpCapturePass(&World, View.Location, View.Rotation, View.Fov, View.Size, Source);
}

double Median(TArray<double> &Values) {
  Values.Sort();
  return Values.Num() ? Values[Values.Num() / 2] : 0;
}

// The key lights moved to channel 2 alone, so a capture shows only the fill; it hands back what each had, to put back.
TArray<TPair<ULightComponent *, FLightingChannels>> KeyChannelsOff(FRig &Rig) {
  TArray<TPair<ULightComponent *, FLightingChannels>> Had;
  for (ADirectionalLight *L : {Rig.Sun, Rig.Moon}) {
    if (ULightComponent *C = L ? L->GetLightComponent() : nullptr) {
      Had.Emplace(C, C->LightingChannels);
      C->SetLightingChannels(false, false, true);
    }
  }
  return Had;
}

void PutChannelsBack(const TArray<TPair<ULightComponent *, FLightingChannels>> &Had) {
  for (const TPair<ULightComponent *, FLightingChannels> &Each : Had) {
    Each.Key->SetLightingChannels(Each.Value.bChannel0, Each.Value.bChannel1, Each.Value.bChannel2);
  }
}

void SetBias(APostProcessVolume &Post, double Bias) {
  FPostProcessSettings &S = Post.Settings;
  S.bOverride_AutoExposureMethod = true;
  S.AutoExposureMethod = AEM_Manual;
  S.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
  S.AutoExposureApplyPhysicalCameraExposure = false;
  S.bOverride_AutoExposureBias = true;
  S.AutoExposureBias = Bias;
}
} // namespace

void Settle(UWorld &World) {
  World.SendAllEndOfFrameUpdates();
  FEditorViewportClient *Client = GetActiveEditorViewportClientForMcp();
  if (!Client) {
    return;
  }
  // The real-time sky capture is spread over many frames unless told otherwise; capture it whole each frame while
  // the rig settles, so the Sky Light shows the sky of now, then put the engine's setting back.
  IConsoleVariable *Slice = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkyLight.RealTimeReflectionCapture.TimeSlice"));
  const int32 Was = Slice ? Slice->GetInt() : 0;
  const EConsoleVariableFlags By = Slice ? EConsoleVariableFlags(Slice->GetFlags() & ECVF_SetByMask) : ECVF_SetByCode;
  if (Slice) {
    Slice->Set(0, By);
  }
  DrawViewportFramesForMcp(Client->Viewport, &World, 3);
  if (Slice) {
    Slice->Set(Was, By);
  }
}

bool ResolveView(const FSpec &Spec, FView &Out, FString &OutWhy) {
  Out.Fov = Spec.Fov;
  if (Spec.bView) {
    Out.Location = Spec.ViewLocation;
    Out.Rotation = Spec.ViewRotation;
    return true;
  }
  const FEditorViewportClient *Client = GetActiveEditorViewportClientForMcp();
  if (!Client) {
    OutWhy = TEXT("no level viewport to measure from: give viewLocation and viewRotation");
    return false;
  }
  Out.Location = Client->GetViewLocation();
  Out.Rotation = Client->GetViewRotation();
  Out.Fov = Client->ViewFOV;
  return true;
}

double MeasureLogAverage(UWorld &World, const FView &View, double *OutClipped, double *OutCrushed, FFrameRead *OutRead) {
  const TArray<FLinearColor> Pixels = Capture(World, View, SCS_FinalColorLDR);
  // Clipping and crushing are judged on surfaces: a sky blown out round the sun, or black at night, is no fault.
  const bool bDepth = OutClipped || OutCrushed || OutRead;
  const TArray<FLinearColor> Depth = bDepth ? Capture(World, View, SCS_SceneDepth) : TArray<FLinearColor>();
  TArray<FString> Drawn;
  const TBitArray<> Sky = Depth.Num() == Pixels.Num() ? SkyPixels(World, View, Depth, Drawn) : TBitArray<>(false, Pixels.Num());
  double LogSum = 0;
  TArray<double> Skies;
  TArray<int32> ClippedAt;
  int32 Crushed = 0, Surfaces = 0;
  for (int32 I = 0; I < Pixels.Num(); ++I) {
    const FLinearColor &P = Pixels[I];
    const double Y = FMath::Max(Luminance(FLinearColor(Linear(P.R), Linear(P.G), Linear(P.B))), Floor);
    LogSum += FMath::Loge(Y);
    if (Sky[I]) {
      Skies.Add(Y);
    } else if (Depth.IsValidIndex(I)) {
      const float Top = FMath::Max3(P.R, P.G, P.B);
      ++Surfaces;
      if (Top >= 0.995f) {
        ClippedAt.Add(I);
      }
      Crushed += Top <= 4.f / 255.f;
    }
  }
  const int32 N = FMath::Max(Surfaces, 1);
  if (OutClipped) {
    *OutClipped = double(ClippedAt.Num()) / N;
  }
  if (OutCrushed) {
    *OutCrushed = double(Crushed) / N;
  }
  if (OutRead) {
    Skies.Sort();
    *OutRead = {Pixels.Num() ? double(Skies.Num()) / Pixels.Num() : 0, Skies.Num() ? Skies[Skies.Num() / 5] : 0,
                MoveTemp(Drawn), MoveTemp(ClippedAt)};
  }
  return Pixels.Num() ? FMath::Exp(LogSum / Pixels.Num()) : 0;
}

bool MeasureRatio(UWorld &World, FRig &Rig, const FView &View, FFrame &Out) {
  USkyLightComponent *Sky = Rig.Sky ? Rig.Sky->GetLightComponent() : nullptr;
  if (!Sky) {
    return false;
  }
  const TArray<FLinearColor> Depth = Capture(World, View, SCS_SceneDepth);
  const float Intensity = Sky->Intensity;
  Sky->SetIntensity(0.f);
  World.SendAllEndOfFrameUpdates();
  const TArray<FLinearColor> Key = Capture(World, View, SCS_SceneColorHDR);
  Sky->SetIntensity(Intensity);
  const TArray<TPair<ULightComponent *, FLightingChannels>> Had = KeyChannelsOff(Rig);
  World.SendAllEndOfFrameUpdates();
  const TArray<FLinearColor> Fill = Capture(World, View, SCS_SceneColorHDR);
  PutChannelsBack(Had);
  World.SendAllEndOfFrameUpdates();
  if (Depth.Num() != Key.Num() || Key.Num() != Fill.Num()) {
    return false;
  }
  TArray<double> Lit;
  for (int32 I = 0; I < Depth.Num(); ++I) {
    if (Depth[I].R < SkyDepth) {
      Lit.Add(Luminance(Key[I]));
    }
  }
  if (Lit.Num() == 0) {
    return false;
  }
  const int32 Surfaces = Lit.Num();
  Lit.Sort();
  const double Bright = Lit[FMath::Min(Surfaces - 1, Surfaces * 9 / 10)];
  TArray<double> Ratios, Scales;
  FLinearColor KeySum = FLinearColor::Black, FillSum = FLinearColor::Black;
  for (int32 I = 0; I < Depth.Num(); ++I) {
    const double K = Luminance(Key[I]), F = Luminance(Fill[I]);
    if (Depth[I].R >= SkyDepth || Bright <= 0 || K <= 0.25 * Bright || F <= 0) {
      continue;
    }
    Ratios.Add((K + F) / F);
    Scales.Add(K / F);
    KeySum += Key[I];
    FillSum += Fill[I];
  }
  Out.LitShare = double(Ratios.Num()) / Depth.Num();
  Out.Ratio = Median(Ratios);
  Out.KeyOverFill = Median(Scales);
  Out.KeyCct = Ratios.Num() ? Cct(KeySum) : 0;
  Out.FillCct = Ratios.Num() ? Cct(FillSum) : 0;
  return true;
}

double Cct(const FLinearColor &C) {
  // Linear sRGB (D65) to CIE XYZ, then McCamy's cubic in n = (x - 0.3320) / (0.1858 - y).
  const double X = 0.4124 * C.R + 0.3576 * C.G + 0.1805 * C.B, Y = 0.2126 * C.R + 0.7152 * C.G + 0.0722 * C.B,
               Z = 0.0193 * C.R + 0.1192 * C.G + 0.9505 * C.B;
  const double Sum = X + Y + Z;
  if (Sum <= 0) {
    return 0;
  }
  const double N = (X / Sum - 0.3320) / (0.1858 - Y / Sum);
  return FMath::Clamp(449.0 * N * N * N + 3525.0 * N * N + 6823.3 * N + 5520.33, 1000.0, 40000.0);
}

double SolveExposure(UWorld &World, FRig &Rig, const FView &View, double Key, int32 &OutRenders) {
  APostProcessVolume &Post = *Rig.Post;
  const double Target = FMath::Log2(KeyTarget(Key));
  OutRenders = 0;
  // A first guess from the light: a grey card under E lux shows 0.18 E / pi; the exposure that maps it to 0.18.
  double Lux = 1.0;
  for (ADirectionalLight *L : {Rig.Sun, Rig.Moon}) {
    if (L && L->GetLightComponent() && -L->GetActorRotation().Pitch > 0) {
      Lux += L->GetLightComponent()->Intensity * FMath::Sin(FMath::DegreesToRadians(-L->GetActorRotation().Pitch));
    }
  }
  const auto Off = [&](double Bias) {
    SetBias(Post, Bias);
    ++OutRenders;
    return FMath::Log2(FMath::Max(MeasureLogAverage(World, View), Floor)) - Target;
  };
  double B0 = FMath::Clamp(FMath::Log2(PI / Lux) + Key, -20.0, 24.0), F0 = Off(B0);
  double B1 = FMath::Clamp(B0 - F0, -20.0, 24.0), F1 = Off(B1);
  double Lo = -20, Hi = 24; // the bracket: Lo too dark, Hi too bright, once known
  while (OutRenders < 10 && FMath::Abs(F1) > 0.1) {
    (F0 < 0 ? Lo : Hi) = F0 < 0 ? FMath::Max(Lo, B0) : FMath::Min(Hi, B0);
    (F1 < 0 ? Lo : Hi) = F1 < 0 ? FMath::Max(Lo, B1) : FMath::Min(Hi, B1);
    double Next = FMath::Abs(F1 - F0) > 1e-6 ? B1 - F1 * (B1 - B0) / (F1 - F0) : B1 - F1;
    if (Next <= Lo || Next >= Hi) {
      Next = (Lo + Hi) / 2; // the secant left the bracket (a flat toe or shoulder of the tone curve): bisect
    }
    B0 = B1;
    F0 = F1;
    B1 = Next;
    F1 = Off(B1);
  }
  if (FMath::Abs(F0) < FMath::Abs(F1)) {
    F1 = Off(B0);
  }
  return F1;
}

bool HoldClipping(UWorld &World, FRig &Rig, const FView &View, double Key, double &Off, double &OutClipped, int32 &OutRenders) {
  APostProcessVolume &Post = *Rig.Post;
  const double Target = FMath::Log2(KeyTarget(Key)), AtKey = Post.Settings.AutoExposureBias;
  const auto Measure = [&](double Bias, double &OutStops) {
    SetBias(Post, Bias);
    ++OutRenders;
    double Share = 0;
    OutStops = FMath::Log2(FMath::Max(MeasureLogAverage(World, View, &Share), Floor)) - Target;
    return Share;
  };
  double Stops = Off;
  OutClipped = Measure(AtKey, Stops);
  if (OutClipped <= MaxClippedShare) {
    return true;
  }
  // Down in tenths of a stop while the frame stays inside the key's band: the tone curve's shoulder makes the clipped
  // share fall faster than the frame darkens, so the first step that holds is the brightest that does.
  for (double Bias = AtKey - 0.1; Bias >= AtKey - KeyToleranceStops; Bias -= 0.1) {
    const double Clipped = Measure(Bias, Stops);
    if (Stops < -(KeyToleranceStops - 0.02)) {
      break;
    }
    if (Clipped <= MaxClippedShare) {
      Off = Stops;
      OutClipped = Clipped;
      return true;
    }
  }
  SetBias(Post, AtKey);
  return false;
}
} // namespace McpLightingMood
