// Copyright (c) 2025 EngineWire Contributors
// Glass optics: the Sellmeier catalogue, Fresnel, Snell, Beer-Lambert (McpGlassOptics.h).
#include "Domains/Glass/McpGlassOptics.h"

namespace McpGlassOptics {
namespace {
struct FRow {
  const TCHAR *Name;
  double B[4], C[4];
  int32 Terms;
  const TCHAR *Source;
};
// C in square micrometres (published as squared wavelengths where the source gives lambda_i).
const FRow Catalogue[] = {
    {TEXT("bk7"), {1.03961212, 0.231792344, 1.01046945, 0}, {0.00600069867, 0.0200179144, 103.560653, 0}, 3, TEXT("Schott N-BK7 crown")},
    {TEXT("fused_silica"), {0.6961663, 0.4079426, 0.8974794, 0}, {0.0684043 * 0.0684043, 0.1162414 * 0.1162414, 9.896161 * 9.896161, 0}, 3, TEXT("Malitson 1965")},
    {TEXT("sf11"), {1.73759695, 0.313747346, 1.89878101, 0}, {0.013188707, 0.0623068142, 155.23629, 0}, 3, TEXT("Schott N-SF11 dense flint")},
    {TEXT("sapphire"), {1.4313493, 0.65054713, 5.3414021, 0}, {0.0726631 * 0.0726631, 0.1193242 * 0.1193242, 18.028251 * 18.028251, 0}, 3, TEXT("Malitson and Dodge 1972, ordinary ray")},
    {TEXT("diamond"), {0.3306, 4.3356, 0, 0}, {0.175 * 0.175, 0.106 * 0.106, 0, 0}, 2, TEXT("Peter 1923")},
    {TEXT("water"), {5.684027565e-1, 1.726177391e-1, 2.086189578e-2, 1.130748688e-1}, {5.101829712e-3, 1.821153936e-2, 2.620722293e-2, 1.069792721e1}, 4, TEXT("Daimon and Masumura 2007, 20 C")},
    {TEXT("acrylic"), {1.1819, 0, 0, 0}, {0.011313, 0, 0, 0}, 1, TEXT("Sultanova et al. 2009, PMMA")},
    {TEXT("polycarbonate"), {1.4182, 0, 0, 0}, {0.021304, 0, 0, 0}, 1, TEXT("Sultanova et al. 2009")},
};
} // namespace

bool FindGlass(const FString &Name, FGlass &Out) {
  for (const FRow &R : Catalogue) {
    if (Name.Equals(R.Name, ESearchCase::IgnoreCase)) {
      Out.Name = R.Name;
      Out.B.Reset();
      Out.C.Reset();
      for (int32 I = 0; I < R.Terms; ++I) {
        Out.B.Add(R.B[I]);
        Out.C.Add(R.C[I]);
      }
      Out.Source = R.Source;
      return true;
    }
  }
  return false;
}

TArray<FString> GlassNames() {
  TArray<FString> Names;
  for (const FRow &R : Catalogue) {
    Names.Add(R.Name);
  }
  return Names;
}

double Index(const FGlass &Glass, double L) {
  double N2 = 1;
  for (int32 I = 0; I < Glass.B.Num(); ++I) {
    N2 += Glass.B[I] * L * L / (L * L - Glass.C[I]);
  }
  return FMath::Sqrt(FMath::Max(N2, 1.0));
}

FVector3d IndexRgb(const FGlass &Glass) { return FVector3d(Index(Glass, Wavelengths[0]), Index(Glass, Wavelengths[1]), Index(Glass, Wavelengths[2])); }

// The d, F and C Fraunhofer lines: 587.56, 486.13 and 656.27 nm.
double Abbe(const FGlass &Glass) { return (Index(Glass, 0.58756) - 1) / FMath::Max(1e-9, Index(Glass, 0.48613) - Index(Glass, 0.65627)); }

double Fresnel(double N1, double N2, double CosI) {
  CosI = FMath::Clamp(CosI, 0.0, 1.0);
  const double Eta = N1 / N2;
  const double Sin2T = Eta * Eta * (1 - CosI * CosI);
  if (Sin2T >= 1) {
    return 1;
  }
  const double CosT = FMath::Sqrt(1 - Sin2T);
  const double Rs = (N1 * CosI - N2 * CosT) / (N1 * CosI + N2 * CosT);
  const double Rp = (N1 * CosT - N2 * CosI) / (N1 * CosT + N2 * CosI);
  return 0.5 * (Rs * Rs + Rp * Rp);
}

double F0(double N) { return FMath::Square((N - 1) / (N + 1)); }

bool Refract(const FVector3d &D, const FVector3d &Nrm, double N1, double N2, FVector3d &Out) {
  const double Eta = N1 / N2;
  const double CosI = -FVector3d::DotProduct(D, Nrm);
  const double Sin2T = Eta * Eta * (1 - CosI * CosI);
  if (Sin2T >= 1) {
    return false;
  }
  Out = (Eta * D + (Eta * CosI - FMath::Sqrt(1 - Sin2T)) * Nrm).GetSafeNormal();
  return true;
}

FVector3d Reflect(const FVector3d &D, const FVector3d &Nrm) { return (D - 2 * FVector3d::DotProduct(D, Nrm) * Nrm).GetSafeNormal(); }

double Absorption(double T, double ThicknessCm) { return -FMath::Loge(FMath::Clamp(T, 1e-6, 1.0)) / FMath::Max(ThicknessCm, 1e-6); }

FWalk Walk(const FBvh &Bvh, const FVector3d &Origin, const FVector3d &Dir, double N, double Sigma, TFunctionRef<double()> Rand, int32 MaxBounces) {
  FWalk W;
  FVector3d P = Origin, D = Dir;
  bool bInside = false;
  int32 On = -1; // the triangle the photon stands on
  for (W.Bounces = 0;; ++W.Bounces) {
    // Off the surface it stands on: its own triangle, and a neighbour of it met within the coordinates' rounding (through
    // their shared edge), are not met again. That noise floor is some 1e-9 of the coordinates, far under any glass.
    const double Noise = On < 0 ? 0 : 1e-9 * (1 + P.GetAbsMax());
    double T = 0;
    int32 Tri = -1;
    if (!Bvh.Trace(P, D, Noise, T, Tri, On)) {
      W.Exit = P;
      W.Dir = D;
      W.bLeft = !bInside;
      return W;
    }
    if (W.Bounces >= MaxBounces) {
      break; // a surface still ahead with no interaction left: inside the glass, or about to meet it again
    }
    W.bHit = true;
    const FVector3d Hit = P + D * T;
    if (bInside) {
      W.Power *= FMath::Exp(-Sigma * T);
      W.Inside += T;
    }
    FVector3d Nrm = Bvh.Normal(Tri);
    // The normal faces the side the photon comes from; the indices follow from which side that is.
    const bool bEntering = FVector3d::DotProduct(D, Nrm) < 0;
    if (!bEntering) {
      Nrm = -Nrm;
    }
    const double N1 = bEntering ? 1.0 : N, N2 = bEntering ? N : 1.0;
    const double R = Fresnel(N1, N2, -FVector3d::DotProduct(D, Nrm));
    FVector3d Next;
    if (Rand() < R || !Refract(D, Nrm, N1, N2, Next)) {
      D = Reflect(D, Nrm);
    } else {
      D = Next;
      bInside = bEntering;
      W.bEntered |= bEntering;
    }
    P = Hit;
    On = Tri;
  }
  W.Exit = P;
  W.Dir = D;
  W.bLeft = false;
  return W;
}
} // namespace McpGlassOptics
