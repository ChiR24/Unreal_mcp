// Copyright (c) 2025 EngineWire Contributors
// The caustic held to the frame (McpGlass.h, FMeasure).
#include "Domains/Glass/McpGlass.h"
#include "Domains/Inspect/Look/McpLookCamera.h"

#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_HIT_RESULT_HEADER
#include "Engine/World.h"
#include "Algo/Accumulate.h"

namespace McpGlass {
namespace {
double Lum(const FVector3d &C) { return 0.2126 * C.X + 0.7152 * C.Y + 0.0722 * C.Z; }
FVector3d Rgb(const FLinearColor &C) { return FVector3d(C.R, C.G, C.B); }

// Lights hidden, or their specular or channels taken away, for some frames, and given back however this scope ends.
struct FHidden {
  TArray<ULightComponent *> Hidden;
  TArray<TPair<ULightComponent *, FLightingChannels>> Unlit;
  TArray<TPair<ULightComponent *, float>> Unspecular;
  ~FHidden() {
    for (ULightComponent *L : Hidden) {
      L->SetVisibility(true);
    }
    for (const TPair<ULightComponent *, FLightingChannels> &U : Unlit) {
      U.Key->SetLightingChannels(U.Value.bChannel0, U.Value.bChannel1, U.Value.bChannel2);
    }
    for (const TPair<ULightComponent *, float> &U : Unspecular) {
      U.Key->SetSpecularScale(U.Value);
    }
  }
  void Hide(ADirectionalLight *Actor) {
    ULightComponent *L = Actor ? Actor->GetLightComponent() : nullptr;
    if (L && L->IsVisible()) {
      L->SetVisibility(false);
      Hidden.Add(L);
    }
  }
  // Taken off every lighting channel rather than hidden: hidden, the sun would take the sky's colour (and so the sky
  // light) with it, and its difference would read the sky's light as the sun's.
  void Unlight(ADirectionalLight *Actor) {
    if (ULightComponent *L = Actor ? Actor->GetLightComponent() : nullptr) {
      Unlit.Emplace(L, L->LightingChannels);
      L->SetLightingChannels(false, false, false);
    }
  }
  void Diffuse(ADirectionalLight *Actor) {
    if (ULightComponent *L = Actor ? Actor->GetLightComponent() : nullptr) {
      Unspecular.Emplace(L, L->SpecularScale);
      L->SetSpecularScale(0.f);
    }
  }
};
} // namespace

bool Measure(UWorld &World, const FVector &Location, const FRotator &Rotation, float Fov, const FIntPoint &Size, const FSun &Sun, const FCaustic &Caustic,
             const TArray<ADirectionalLight *> &Lights, const AActor &GlassActor, const McpGlassOptics::FBvh &Glass, FMeasure &Out, FString &OutWhy) {
  McpLook::FCameraOptions Options;
  Options.bTemporal = false;
  Options.bLensEffects = false;
  // A white Lambertian surface under the sun exposed near 1, so the half-float scene colour the frame is drawn in keeps
  // the caustics' peaks (several suns) in range; the capture reads it back unexposed.
  Options.ManualExposureBias = float(-FMath::Log2(FMath::Max(1.0, Lum(Rgb(Sun.Irradiance)) / PI)));
  McpLook::FFrameCamera Camera(World, Location, Rotation, Fov, Size, Options);
  // The sun drawn with its diffuse light alone, as the caustic lights are: its specular highlight would read as more sun
  // than a diffuse surface receives (on open ground at noon, 16% more).
  FHidden Diffuse;
  Diffuse.Diffuse(Sun.Light);
  const TArray<FLinearColor> All = Camera.Draw(SCS_SceneColorHDR, 3);
  TArray<FLinearColor> NoCaustic, Dark;
  {
    FHidden Hidden;
    for (ADirectionalLight *L : Lights) {
      Hidden.Hide(L);
    }
    NoCaustic = Camera.Draw(SCS_SceneColorHDR, 3);
    Hidden.Unlight(Sun.Light);
    Dark = Camera.Draw(SCS_SceneColorHDR, 3);
  }
  const TArray<FLinearColor> Depth = Camera.Draw(SCS_SceneDepth, 1), Normal = Camera.Draw(SCS_Normal, 1), Base = Camera.Draw(SCS_BaseColor, 1);
  const FIntPoint S = Camera.Size();
  const int32 N = S.X * S.Y;
  if (All.Num() != N || NoCaustic.Num() != N || Dark.Num() != N || Depth.Num() != N || Normal.Num() != N || Base.Num() != N) {
    OutWhy = TEXT("a frame could not be drawn: ") + Camera.NotDrawnWhy();
    return false;
  }
  // Each pixel's world point: its view ray (horizontal field of view) scaled to the frame's depth along the view axis.
  const FRotationMatrix Axes(Rotation);
  const FVector3d Forward = Axes.GetUnitAxis(EAxis::X), Right = Axes.GetUnitAxis(EAxis::Y), Up = Axes.GetUnitAxis(EAxis::Z);
  const double Tan = FMath::Tan(FMath::DegreesToRadians(0.5 * Fov));
  const FVector3d ToSun = -Sun.Dir, E = Rgb(Sun.Irradiance) / PI;
  TArray<FVector3d> Unit; // per pixel: base x cos x E / pi, the frame's value per unit k and unit share
  TArray<FVector3d> Share;
  TArray<int32> Index;
  TArray<FVector3d> Sunlit;
  TArray<bool> Under;
  TArray<double> Ratios[3];
  const FCollisionQueryParams PastGlass(TEXT("McpGlassMeasure"), true, &GlassActor);
  for (int32 I = 0; I < N; ++I) {
    const double Z = Depth[I].R;
    const FVector3d Nrm = Rgb(Normal[I]).GetSafeNormal();
    const double Cos = Nrm | ToSun;
    if (Z <= 0 || Z > 1e7 || Cos <= 0.05) {
      continue; // sky, or facing away from the sun (where neither the sun nor the caustics fall)
    }
    const double X = (2 * (I % S.X + 0.5) / S.X - 1) * Tan, Y = (1 - 2 * (I / S.X + 0.5) / S.Y) * Tan * S.Y / S.X;
    const FVector3d P = FVector3d(Location) + (Forward + Right * X + Up * Y) * Z;
    // Seen through the glass, a surface shows its transmittance and refraction too: left out.
    const FVector3d Ray = P - FVector3d(Location);
    double Seen;
    int32 SeenTri;
    if (Glass.Trace(FVector3d(Location), Ray.GetSafeNormal(), 0, Seen, SeenTri) && Seen < Ray.Size() - 1) {
      continue;
    }
    // The caustic lights are shadowed by what is on their channel: their share, projected along the sun, falls on the
    // first surface on channel 1 it meets. A point with such a surface between it and the sun (the floor under a table
    // the caustic lies on) gets none of it; what shades the glass is off the channel, its shade in the trace already.
    // Traced from 2 cm off the surface along its normal: the point read back from the depth frame may lie a little under
    // the surface it was drawn on. A point whose way to the sun the search cannot follow to an end is left out, counted.
    const FSunRay ToLight = SunBlocker(World, P + Nrm * 2.0, ToSun, PastGlass, true);
    if (!ToLight.bResolved) {
      ++Out.Unresolved;
      continue;
    }
    const bool bHidden = ToLight.By != nullptr;
    const FVector3d U = Rgb(Base[I]) * Cos * E;
    ++Out.Pixels;
    Index.Add(I);
    Unit.Add(U);
    Out.Hidden += bHidden;
    // Nor do they light a surface off their channel (what shades the glass): the surface the pixel shows, found along its
    // view ray through the collision, within 10 cm of the depth frame's point (else the collision does not show it).
    const UPrimitiveComponent *Shown = nullptr;
    FHitResult ShownHit;
    if (World.LineTraceSingleByChannel(ShownHit, Location, FVector(P + Ray.GetSafeNormal() * 10.0), ECC_Visibility, PastGlass) &&
        FMath::Abs(ShownHit.Distance - Ray.Size()) <= 10.0) {
      Shown = ShownHit.GetComponent();
    }
    const bool bOff = Shown && !Shown->LightingChannels.bChannel1;
    Out.OffChannel += bOff && !bHidden;
    Share.Add(bHidden || bOff ? FVector3d::ZeroVector : ShareAt(Caustic, P));
    double T;
    int32 Tri;
    const bool bUnder = Glass.Trace(P + ToSun * 0.5, ToSun, 0, T, Tri);
    Out.UnderGlass += bUnder;
    Under.Add(bUnder);
    Sunlit.Add(Rgb(NoCaustic[I]) - Rgb(Dark[I]));
    for (int32 C = 0; C < 3; ++C) {
      if (!bUnder && Base[I].Component(C) > 0.03f && Cos > 0.25 && U[C] > 0) {
        Ratios[C].Add(Sunlit.Last()[C] / U[C]);
      }
    }
  }
  // k: the sunlit surfaces' ratio, shadowed ones (near 0) left out: the median of those above half the 90th percentile.
  // Only the channels the sun emits are calibrated: one it lacks has no ratio, and nothing of it is predicted (k 0).
  bool bCalibrated = true;
  for (int32 C = 0; C < 3; ++C) {
    Out.Active[C] = E[C] > 0 ? 1 : 0;
    TArray<double> &R = Ratios[C];
    R.Sort();
    const double Top = R.Num() ? R[R.Num() * 9 / 10] : 0;
    TArray<double> Bright;
    for (const double V : R) {
      if (V > 0.5 * Top) {
        Bright.Add(V);
      }
    }
    Out.K[C] = Bright.Num() ? Bright[Bright.Num() / 2] : 0;
    Out.SunPixels = FMath::Max(Out.SunPixels, Bright.Num());
    bCalibrated &= !(E[C] > 0) || Out.K[C] > 0;
  }
  if (Out.SunPixels < 16 || !bCalibrated || Out.Active.GetMax() <= 0) {
    OutWhy = TEXT("too little sunlit surface in view to calibrate the frame: aim the view at the glass and the ground it lights");
    return false;
  }
  // The footprint: pixels where the predicted or the drawn caustic is above 2% of the brightest predicted.
  double Brightest = 0;
  TArray<double> Pred, Rend, Left;
  for (int32 J = 0; J < Index.Num(); ++J) {
    Brightest = FMath::Max(Brightest, Lum(Out.K * Unit[J] * Share[J]));
  }
  for (int32 J = 0; J < Index.Num(); ++J) {
    const int32 I = Index[J];
    const FVector3d P = Out.K * Unit[J] * Share[J], R = Rgb(All[I]) - Rgb(NoCaustic[I]);
    if (FMath::Max(Lum(P), Lum(R)) > 0.02 * Brightest) {
      ++Out.Footprint;
      Out.Predicted += P;
      Out.Rendered += R;
      Pred.Add(Lum(P));
      Rend.Add(Lum(R));
    }
  }
  // The glass's shadow: what share of the sun still reaches the surfaces the glass stands in front of.
  for (int32 J = 0; J < Index.Num(); ++J) {
    const double Full = Lum(Out.K * Unit[J]);
    if (Under[J] && Full > 0) {
      Left.Add(Lum(Sunlit[J]) / Full);
    }
  }
  Left.Sort();
  Out.ShadowSamples = Left.Num();
  Out.ShadowLeft = Left.Num() ? Left[Left.Num() / 2] : 0;
  const double Mp = Pred.Num() ? Algo::Accumulate(Pred, 0.0) / Pred.Num() : 0, Mr = Rend.Num() ? Algo::Accumulate(Rend, 0.0) / Rend.Num() : 0;
  double Spr = 0, Spp = 0, Srr = 0;
  for (int32 J = 0; J < Pred.Num(); ++J) {
    Spr += (Pred[J] - Mp) * (Rend[J] - Mr), Spp += FMath::Square(Pred[J] - Mp), Srr += FMath::Square(Rend[J] - Mr);
  }
  Out.Correlation = Spp > 0 && Srr > 0 ? Spr / FMath::Sqrt(Spp * Srr) : 0;
  return true;
}
} // namespace McpGlass
