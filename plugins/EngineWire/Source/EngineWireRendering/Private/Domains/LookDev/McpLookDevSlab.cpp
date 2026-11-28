// Copyright (c) 2025 EngineWire Contributors
// The slab as the engine shades it under a directional light (McpLookDev.h): SubstrateEvaluation.ush's slab path at
// either Substrate shading quality (Substrate_Vis_GGX, the energy terms' colour), with or without energy conservation
// (USE_ENERGY_CONSERVATION), Lambert or rough (EON) diffuse, no anisotropy, fuzz or glint.
#include "Domains/LookDev/McpLookDev.h"

#include "Async/ParallelFor.h"

namespace McpLookDev {
namespace LookDevSlab {
constexpr int32 Table = 32; // r.Shading.EnergyConservation.Resolution

double DGgx(double A2, double NoH) {
  const double D = (NoH * A2 - NoH) * NoH + 1;
  return A2 / (PI * D * D);
}
// The exact height-correlated Smith visibility G2 / (4 NoV NoL) for GGX (Heitz 2014).
double VisSmithJoint(double A2, double NoV, double NoL) {
  const double V = NoL * FMath::Sqrt(NoV * (NoV - NoV * A2) + A2), L = NoV * FMath::Sqrt(NoL * (NoL - NoL * A2) + A2);
  return 0.5 / (V + L);
}
// Vis_SmithJointApprox: the shading quality 0 visibility (the square roots replaced by their linear fits in alpha).
double VisSmithJointApprox(double A2, double NoV, double NoL) {
  const double A = FMath::Sqrt(A2);
  return 0.5 / (NoL * (NoV * (1 - A) + A) + NoV * (NoL * (1 - A) + A));
}
double SmithG1(double A2, double NoX) { return 2 * NoX / (NoX + FMath::Sqrt(A2 + (1 - A2) * NoX * NoX)); }

// One table entry: the GGX lobe's directional albedo with F = 1 and with the Schlick weight (1 - VoH)^5, by stratified
// sampling of the visible normals (Heitz 2018), each sample weighted G2 / G1(V), as the engine's table builder does.
FVector2d Integrate(double NoV, double Roughness) {
  const double Alpha = Roughness * Roughness, A2 = Alpha * Alpha;
  const FVector3d V(FMath::Sqrt(FMath::Max(0.0, 1 - NoV * NoV)), 0, NoV);
  constexpr int32 N = 96;
  FVector2d Sum(0, 0);
  // The view stretched to the hemisphere configuration.
  const FVector3d Vh = FVector3d(Alpha * V.X, Alpha * V.Y, V.Z).GetSafeNormal();
  const FVector3d T1 = Vh.Z < 0.9999 ? (FVector3d(0, 0, 1) ^ Vh).GetSafeNormal() : FVector3d(1, 0, 0);
  const FVector3d T2 = Vh ^ T1;
  for (int32 I = 0; I < N; ++I) {
    for (int32 J = 0; J < N; ++J) {
      const double U1 = (I + 0.5) / N, U2 = (J + 0.5) / N;
      const double R = FMath::Sqrt(U1), Phi = 2 * PI * U2;
      double P1 = R * FMath::Cos(Phi), P2 = R * FMath::Sin(Phi);
      const double S = 0.5 * (1 + Vh.Z);
      P2 = (1 - S) * FMath::Sqrt(FMath::Max(0.0, 1 - P1 * P1)) + S * P2;
      const FVector3d Nh = T1 * P1 + T2 * P2 + Vh * FMath::Sqrt(FMath::Max(0.0, 1 - P1 * P1 - P2 * P2));
      const FVector3d H = FVector3d(Alpha * Nh.X, Alpha * Nh.Y, FMath::Max(0.0, Nh.Z)).GetSafeNormal();
      const double VoH = V | H;
      const FVector3d L = H * (2 * VoH) - V;
      if (L.Z > 0) {
        const double W = VisSmithJoint(A2, NoV, L.Z) * 4 * NoV * L.Z / SmithG1(A2, NoV); // G2 / G1
        Sum += FVector2d(W, W * FMath::Pow(1 - VoH, 5.0));
      }
    }
  }
  return Sum / double(N * N);
}

const TArray<FVector2d> &EnergyTable() {
  static const TArray<FVector2d> Values = [] {
    TArray<FVector2d> T;
    T.SetNum(Table * Table);
    ParallelFor(Table, [&T](int32 Y) {
      for (int32 X = 0; X < Table; ++X) {
        T[Y * Table + X] = Integrate(FMath::Max((X + 0.5) / Table, 1e-8), (Y + 0.5) / Table);
      }
    });
    return T;
  }();
  return Values;
}

struct FEnergy {
  FVector3d W;         // the multiple-scattering weight
  double Preservation; // what the lobe leaves the diffuse
};
// ComputeGGXSpecEnergyTerms and ComputeEnergyPreservation. Full quality: per channel, the preservation from the albedo's
// luminance. Approximate (USE_ACHROMATIC_BXDF_ENERGY): one weight from max(F0) and max(F90). Without energy conservation
// the lobe is single scattering and leaves the diffuse all the light.
FEnergy SpecEnergy(double Roughness, double NoV, const FVector3d &F0, const FVector3d &F90, const FShading &Sh) {
  FEnergy Out{FVector3d(1), 1};
  if (!Sh.bEnergyConservation) {
    return Out;
  }
  const FVector2d E = GgxEnergy(NoV, Roughness);
  const auto Terms = [&E](double F0c, double F90c, double &W) {
    W = 1 + F0c * ((1 - E.X) / E.X);
    return W * (E.X * F0c + E.Y * (F90c - F0c));
  };
  if (Sh.bApproximate) {
    double W;
    Out.Preservation = 1 - Terms(F0.GetMax(), F90.GetMax(), W);
    Out.W = FVector3d(W);
    return Out;
  }
  FVector3d Albedo;
  for (int32 C = 0; C < 3; ++C) {
    Albedo[C] = Terms(F0[C], F90[C], Out.W[C]);
  }
  Out.Preservation = 1 - (0.2126390059 * Albedo.X + 0.7151686788 * Albedo.Y + 0.0721923154 * Albedo.Z); // Luminance() in sRGB working colour
  return Out;
}

// Diffuse_GGX_Rough at ROUGH_DIFFUSE_BRDF_VERSION 3: Diffuse_EON (Portsmouth et al. 2025, energy-preserving Oren-Nayar
// in the engine's first-order form, its albedo inverted to Lambert's colour) at 0.4 the slab's roughness.
FVector3d DiffuseEon(const FVector3d &Albedo, double Roughness, double NoV, double NoL, double VoH) {
  const double R = 0.4 * Roughness, VoL = 2 * VoH * VoH - 1;
  const FVector3d Rho = Albedo * (FVector3d(1) + (FVector3d(0.189468) - Albedo * 0.189468) * R);
  const double S = VoL - NoV * NoL, SOverT = FMath::Max(S / FMath::Max(1e-6, FMath::Max(NoV, NoL)), S);
  const double Af = 1 - R * (1 - 1 / (1 + (0.5 - 2 / (3 * PI))));
  const double Ss = Af * (1 + R * SOverT), Ms = 1 - Af * (1 + R * (0.262048 - 0.262048 * NoV));
  return Rho * (FVector3d(Ss) + Rho * Ms) / PI;
}

FVector3d Lobe(double Roughness, const FVector3d &F0, const FVector3d &F90, double NoV, double NoL, double NoH, double VoH, const FShading &Sh, FEnergy &OutEnergy) {
  const double R = FMath::Clamp(Roughness, MinRoughness, 1.0), A2 = FMath::Pow(R, 4.0);
  OutEnergy = SpecEnergy(R, NoV, F0, F90, Sh);
  const double Fc = FMath::Pow(1 - VoH, 5.0);
  const FVector3d F = F90 * Fc + F0 * (1 - Fc);
  const double Vis = Sh.bApproximate ? VisSmithJointApprox(A2, NoV, NoL) : VisSmithJoint(A2, NoV, NoL);
  return OutEnergy.W * F * (DGgx(A2, NoH) * Vis);
}
} // namespace LookDevSlab

FVector2d GgxEnergy(double NoV, double Roughness) {
  using namespace LookDevSlab;
  // Bilinear between texel centres, clamped at the edges, as the engine samples its table.
  const TArray<FVector2d> &T = EnergyTable();
  const double X = FMath::Clamp(NoV * Table - 0.5, 0.0, Table - 1.0), Y = FMath::Clamp(Roughness * Table - 0.5, 0.0, Table - 1.0);
  const int32 X0 = FMath::Min(int32(X), Table - 2), Y0 = FMath::Min(int32(Y), Table - 2);
  const double Fx = X - X0, Fy = Y - Y0;
  const auto At = [&T](int32 I, int32 J) { return T[J * Table + I]; };
  return (At(X0, Y0) * (1 - Fx) + At(X0 + 1, Y0) * Fx) * (1 - Fy) + (At(X0, Y0 + 1) * (1 - Fx) + At(X0 + 1, Y0 + 1) * Fx) * Fy;
}

const TCHAR *GBufferName(EGBuffer G) { return G == EGBuffer::Blendable ? TEXT("blendable") : TEXT("adaptive"); }
const TCHAR *QualityName(const FShading &Sh) { return Sh.bApproximate ? TEXT("approximate") : TEXT("full"); }

// SubstrateBakeHazinessToSingleRoughness, SubstrateBakeF90ToReflectivity, the export to base colour, metallic and
// specular (F0RGBToMetallic, F0RGBToDielectricSpecular) and SubstrateReadGBufferBSDF's slab from them.
FSlab Blendable(const FSlab &S, double NoV) {
  FSlab Out;
  Out.Roughness = S.HazeWeight > 0 ? FMath::Lerp(S.Roughness, S.HazeRoughness, S.HazeWeight) : S.Roughness;
  FVector3d F0 = S.F0;
  if (S.F90.GetMin() < 1) {
    FVector3d F90(FMath::Clamp(S.F90.X, 0.0, 1.0), FMath::Clamp(S.F90.Y, 0.0, 1.0), FMath::Clamp(S.F90.Z, 0.0, 1.0));
    const double Divisor = F90.GetMax();
    F90 = Divisor > 0 ? F90 / Divisor : FVector3d(1);
    FVector3d F0Scale = FVector3d(1) + (F90 - FVector3d(1)) * FMath::Pow((1 - NoV) * 1.2, 5.0); // not saturated, as the engine's
    F0Scale = FVector3d(1) + (F0Scale - FVector3d(1)) * FMath::Clamp(1 - 2 * Out.Roughness, 0.0, 1.0);
    F0 *= F0Scale;
  }
  const double Metallic = FMath::Clamp((F0.GetMax() - 0.08) / (0.4 - 0.08), 0.0, 1.0);
  const double Specular = FMath::Clamp(F0.GetMax() / 0.08, 0.0, 1.0);
  const FVector3d Base = S.Diffuse + (F0 - S.Diffuse) * Metallic;
  Out.Diffuse = Base * (1 - Metallic);
  Out.F0 = FVector3d(0.08 * Specular) + (Base - FVector3d(0.08 * Specular)) * Metallic;
  Out.F90 = FVector3d(1);
  Out.HazeWeight = 0;
  return Out;
}

FVector3d EvalSlab(const FSlab &Given, const FVector3d &L, const FVector3d &V, const FShading &Sh) {
  using namespace LookDevSlab;
  const double NoL = L.Z, NoV = V.Z;
  if (NoL <= 0 || NoV <= 0) {
    return FVector3d::ZeroVector;
  }
  const FSlab S = Sh.GBuffer == EGBuffer::Blendable ? Blendable(Given, NoV) : Given;
  const FVector3d H = (L + V).GetSafeNormal();
  const double NoH = FMath::Clamp(H.Z, 0.0, 1.0), VoH = FMath::Clamp(V | H, 0.0, 1.0);
  // Specular micro-occlusion: F0 below 2% is read as shadowing, and takes F90 down with it.
  const FVector3d F90 = S.F90 * FMath::Clamp(50 * S.F0.GetMax(), 0.0, 1.0);
  FEnergy Primary, Haze;
  FVector3d Spec = Lobe(S.Roughness, S.F0, F90, NoV, NoL, NoH, VoH, Sh, Primary);
  double Preservation = Primary.Preservation;
  if (S.HazeWeight > 0) {
    const FVector3d Second = Lobe(S.HazeRoughness, S.F0, F90, NoV, NoL, NoH, VoH, Sh, Haze);
    Spec = Spec * (1 - S.HazeWeight) + Second * S.HazeWeight;
    Preservation = FMath::Lerp(Preservation, Haze.Preservation, S.HazeWeight);
  }
  const FVector3d Diffuse = Sh.bRoughDiffuse ? DiffuseEon(S.Diffuse, FMath::Clamp(S.Roughness, MinRoughness, 1.0), NoV, NoL, VoH) : S.Diffuse / PI;
  return Diffuse * Preservation + Spec;
}
} // namespace McpLookDev
