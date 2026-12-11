// Copyright (c) 2025 EngineWire Contributors
// The toon audit's ground truth and its outline and band measures (McpToonLook.h, McpToonLookTruth.h).
//  - True contours, from what the look's shader never sees: the per-actor stencil the probe drew, the scene depth and
//    the world normals. A pixel is on a silhouette when a 4-neighbour belongs to another actor (or the sky) and lies
//    behind it; on a self-occlusion when its 1/z bulges against both neighbours on an axis by more than 5% of itself;
//    on a fold when a neighbour of the same actor turns more than creaseDegrees.
//  - The drawn outline, from two final frames of the look with its outline's ink painted black (0) and then white (8,
//    drawn as white): only the ink changed between them, lifting each pixel by the share of it the outline covers, so a
//    pixel is drawn where every channel rises by more than half.
//  - Recall: true silhouette pixels (a pixel off the frame's border) with drawn outline within 1 pixel. Precision: drawn
//    pixels within width + 1 pixels of any true contour. Width: drawn pixels over the true contour pixels they cover.
//  - Flatness: inside each band (pixels farther than softness from its thresholds, outline excluded, none clipped or
//    crushed by the tone curve) the regression slope of log2(final / base) on s within each albedo (fixed effects): the
//    stops the frame moves per stop of light, about 0 when the band is flat; the audit sets it over the same slope
//    without the look, the share of the light's variation the band still passes, either way.
#include "Domains/Toon/McpToonLookTruth.h"

namespace McpToonLook {
namespace {
double Linear(float Encoded) {
  const double C = FMath::Clamp(Encoded, 0.f, 1.f);
  return C <= 0.04045 ? C / 12.92 : FMath::Pow((C + 0.055) / 1.055, 2.4);
}
double Lum(const FLinearColor &C) { return 0.2126 * C.R + 0.7152 * C.G + 0.0722 * C.B; }
double LumSrgb(const FLinearColor &C) { return 0.2126 * Linear(C.R) + 0.7152 * Linear(C.G) + 0.0722 * Linear(C.B); }

// Distance (chessboard) from every pixel to the nearest set pixel, up to Cap.
TArray<int32> Distance(const TArray<bool> &Set, const FIntPoint &Size, int32 Cap) {
  const int32 N = Size.X * Size.Y;
  TArray<int32> D;
  D.Init(Cap + 1, N);
  TArray<int32> Queue;
  for (int32 I = 0; I < N; ++I) {
    if (Set[I]) {
      D[I] = 0;
      Queue.Add(I);
    }
  }
  for (int32 Head = 0; Head < Queue.Num(); ++Head) {
    const int32 I = Queue[Head], X = I % Size.X, Y = I / Size.X;
    if (D[I] >= Cap) {
      continue;
    }
    for (int32 Dy = -1; Dy <= 1; ++Dy) {
      for (int32 Dx = -1; Dx <= 1; ++Dx) {
        const int32 Nx = X + Dx, Ny = Y + Dy;
        if (Nx >= 0 && Ny >= 0 && Nx < Size.X && Ny < Size.Y && D[Ny * Size.X + Nx] > D[I] + 1) {
          D[Ny * Size.X + Nx] = D[I] + 1;
          Queue.Add(Ny * Size.X + Nx);
        }
      }
    }
  }
  return D;
}
} // namespace

FTruth Contours(const FProbe &Probe, const TArray<FLinearColor> &Depth, const TArray<FLinearColor> &Normal, double CreaseDegrees) {
  const FIntPoint S = Probe.Size;
  const int32 N = S.X * S.Y;
  FTruth T;
  T.Silhouette.Init(false, N);
  T.Any.Init(false, N);
  const double CosCrease = FMath::Cos(FMath::DegreesToRadians(CreaseDegrees));
  const auto Inv = [&](int32 I) { return 1.0 / FMath::Max(1.0, double(Depth[I].R)); };
  for (int32 Y = 1; Y + 1 < S.Y; ++Y) {
    for (int32 X = 1; X + 1 < S.X; ++X) {
      const int32 I = Y * S.X + X;
      if (!Probe.Surface[I]) {
        continue;
      }
      const FVector N0 = FVector(Normal[I].R, Normal[I].G, Normal[I].B).GetSafeNormal();
      const int32 Axis[2][2] = {{I - 1, I + 1}, {I - S.X, I + S.X}};
      for (const auto &Pair : Axis) {
        const double Bulge = 2 * Inv(I) - Inv(Pair[0]) - Inv(Pair[1]);
        T.Any[I] |= Bulge > 0.05 * Inv(I);
        for (const int32 J : Pair) {
          const bool bOther = !Probe.Surface[J] || Probe.Stencil[J] != Probe.Stencil[I];
          if (bOther && (!Probe.Surface[J] || Depth[J].R > Depth[I].R)) {
            T.Silhouette[I] = true;
          }
          const FVector Nj = FVector(Normal[J].R, Normal[J].G, Normal[J].B).GetSafeNormal();
          T.Any[I] |= !bOther && FVector::DotProduct(N0, Nj) < CosCrease;
        }
      }
      T.Any[I] |= T.Silhouette[I];
    }
  }
  return T;
}

TArray<bool> Drawn(const TArray<FLinearColor> &Dark, const TArray<FLinearColor> &Light) {
  TArray<bool> D;
  D.Init(false, Dark.Num());
  for (int32 I = 0; I < Dark.Num() && I < Light.Num(); ++I) {
    // Painting the outline from black to white lifts every channel of a pixel by the share of it the outline covers:
    // the pixel is outline when that share is the most of it.
    const FLinearColor Lift = Light[I] - Dark[I];
    D[I] = FMath::Min3(Lift.R, Lift.G, Lift.B) > 0.5f;
  }
  return D;
}

FOutlineScore ScoreOutline(const FTruth &Truth, const TArray<bool> &DrawnMask, const FIntPoint &Size, double Width) {
  FOutlineScore O;
  const int32 Reach = FMath::CeilToInt(Width) + 1;
  const TArray<int32> ToDrawn = Distance(DrawnMask, Size, Reach + 1);
  const TArray<int32> ToTruth = Distance(Truth.Any, Size, Reach + 1);
  int32 Sil = 0, Found = 0, Drawn = 0, Near = 0, Covered = 0;
  for (int32 I = 0; I < DrawnMask.Num(); ++I) {
    if (Truth.Silhouette[I]) {
      ++Sil;
      Found += ToDrawn[I] <= 1;
    }
    if (Truth.Any[I] && ToDrawn[I] <= 1) {
      ++Covered;
    }
    if (DrawnMask[I]) {
      ++Drawn;
      Near += ToTruth[I] <= Reach;
    }
  }
  O.Silhouettes = Sil;
  O.Drawn = Drawn;
  O.Covered = Covered;
  O.Recall = Sil ? double(Found) / Sil : 1;
  O.Precision = Drawn ? double(Near) / Drawn : 0;
  O.Width = Covered ? double(Drawn) / Covered : 0;
  return O;
}

TArray<FBandScore> ScoreBands(const FProbe &Probe, const FParams &Params, const TArray<FLinearColor> &Final, const TArray<FLinearColor> &Base, const TArray<bool> &DrawnMask) {
  const int32 Bands = Params.Bands.Levels.Num();
  TArray<FBandScore> Out;
  Out.SetNum(Bands);
  // Per band and per albedo (log2 base in sixteenths of a stop), the moments of y = log2(final / base) and s, for the
  // within-albedo (fixed effects) regression slope of y on s: how many stops the frame still moves per stop of light
  // among pixels of one albedo. Holding the albedo exactly rather than linearly matters because the tone curve bends:
  // one flat band over albedos a stop apart lands at display values whose log is not linear in the albedo.
  struct FMoments {
    double N = 0, Y = 0, S = 0, SS = 0, YS = 0;
  };
  TArray<TMap<int32, FMoments>> M;
  M.SetNum(Bands);
  int32 Surfaces = 0;
  for (int32 I = 0; I < Probe.S.Num(); ++I) {
    if (!Probe.Surface[I]) {
      continue;
    }
    ++Surfaces;
    const int32 Bd = FMath::Clamp(Probe.Band[I], 0, Bands - 1);
    ++Out[Bd].Pixels;
    bool bInterior = !DrawnMask[I];
    // Away from the band's edges: beyond the softened edge, and beyond three standard deviations of the frame's noise in
    // s, which moves a pixel that close to a threshold into the next band from one frame to the next.
    const double Margin = FMath::Max3(Params.Softness, 0.05, 3 * Probe.SNoise);
    for (const double T : Params.Bands.Thresholds) {
      bInterior &= FMath::Abs(Probe.S[I] - T) > Margin;
    }
    const double BaseY = FMath::Max(Lum(Base[I]), 0.02), FinalY = LumSrgb(Final[I]);
    // A pixel the tone curve clipped or crushed says nothing about the light.
    if (!bInterior || !FMath::IsFinite(FinalY) || FinalY < 2e-3 || FinalY > 0.98) {
      continue;
    }
    const double Y = FMath::Log2(FinalY / BaseY), S = Probe.S[I];
    FMoments &A = M[Bd].FindOrAdd(FMath::FloorToInt(16 * FMath::Log2(BaseY)));
    A.N += 1;
    A.Y += Y;
    A.S += S;
    A.SS += S * S;
    A.YS += Y * S;
    ++Out[Bd].Interior;
  }
  for (int32 Bd = 0; Bd < Bands; ++Bd) {
    Out[Bd].Share = Surfaces ? double(Out[Bd].Pixels) / Surfaces : 0;
    // Summed within each albedo: Cov(y, s) and Var(s) about the albedo's own means.
    double N = 0, Num = 0, Den = 0;
    for (const TPair<int32, FMoments> &G : M[Bd]) {
      const FMoments &A = G.Value;
      N += A.N;
      Num += A.YS - A.Y * A.S / A.N;
      Den += A.SS - A.S * A.S / A.N;
    }
    if (N < 24 || Den <= 1e-12 * N) {
      continue; // too few pixels, or one light level per albedo: nothing to follow
    }
    Out[Bd].Slope = Num / Den;
    Out[Bd].bMeasured = true;
  }
  return Out;
}

double LogAverage(const TArray<FLinearColor> &Final, const TArray<bool> &Skip) {
  double Sum = 0;
  int32 N = 0;
  for (int32 I = 0; I < Final.Num(); ++I) {
    if (Skip.IsValidIndex(I) && Skip[I]) {
      continue;
    }
    const double Y = LumSrgb(Final[I]);
    if (FMath::IsFinite(Y)) { // a renderer's stray NaN says nothing about the frame
      Sum += FMath::Loge(FMath::Max(Y, 1e-5));
      ++N;
    }
  }
  return N ? FMath::Exp(Sum / N) : 0;
}
} // namespace McpToonLook
