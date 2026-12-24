// Copyright (c) 2025 EngineWire Contributors
// The slab fitted to a measurement (McpLookDev.h): Levenberg-Marquardt with Marquardt's diagonal scaling over twelve
// unconstrained parameters, each mapped to its range by a logistic, from several starts, the best kept.
// The samples are the training frames' pixels (Samples below). The residual per sample and channel is
// log(1 + f cos(theta_i) / Tau) of the model less that of the measurement, weighted by the pixels it stands for.
#include "Domains/LookDev/McpLookDev.h"
#include "Domains/LookDev/McpLookDevCholesky.h"

#include "Async/ParallelFor.h"
#include "HAL/PlatformTime.h"

namespace McpLookDev {
namespace LookDevFit {
constexpr int32 Params = 12;
using FParams = TStaticArray<double, Params>;

struct FSample {
  FVector3d L, V, Target; // Target: the compressed measurement per channel
  double CosI = 0, Weight = 0;
};

double Logistic(double X) { return 1 / (1 + FMath::Exp(-X)); }
double Logit(double P) {
  P = FMath::Clamp(P, 1e-6, 1 - 1e-6);
  return FMath::Loge(P / (1 - P));
}
constexpr double RoughLo = MinRoughness, RoughHi = 1.0;

// The blendable GBuffer keeps base colour, metallic, specular and roughness only: there F90 is 1 and the haze is off
// (the parameters held, their Jacobian columns zero), as what it would carry of them is a view-dependent tint of F0.
FSlab ToSlab(const FParams &X, const FShading &Sh) {
  FSlab S;
  for (int32 C = 0; C < 3; ++C) {
    S.Diffuse[C] = Logistic(X[C]);
    S.F0[C] = Logistic(X[3 + C]);
    S.F90[C] = Logistic(X[6 + C]);
  }
  S.Roughness = RoughLo + (RoughHi - RoughLo) * Logistic(X[9]);
  S.HazeWeight = Logistic(X[10]);
  S.HazeRoughness = RoughLo + (RoughHi - RoughLo) * Logistic(X[11]);
  if (Sh.GBuffer == EGBuffer::Blendable) {
    S.F90 = FVector3d(1);
    S.HazeWeight = 0;
  }
  return S;
}
FParams FromSlab(const FSlab &S) {
  FParams X;
  for (int32 C = 0; C < 3; ++C) {
    X[C] = Logit(S.Diffuse[C]);
    X[3 + C] = Logit(S.F0[C]);
    X[6 + C] = Logit(S.F90[C]);
  }
  X[9] = Logit((S.Roughness - RoughLo) / (RoughHi - RoughLo));
  X[10] = Logit(S.HazeWeight);
  X[11] = Logit((S.HazeRoughness - RoughLo) / (RoughHi - RoughLo));
  return X;
}

FVector3d Compress(const FVector3d &F, double CosI, double Tau) {
  return FVector3d(FMath::Loge(1 + FMath::Max(0.0, F.X) * CosI / Tau), FMath::Loge(1 + FMath::Max(0.0, F.Y) * CosI / Tau), FMath::Loge(1 + FMath::Max(0.0, F.Z) * CosI / Tau));
}

// The samples one sphere frame holds: with the light at Angle from the view, every pixel's light and view are Angle
// apart, so the frame is the theta_d = Angle / 2 slice of the measurement, over theta_h (square-root scale, as the
// database's, dense at the peak) and phi_d; each sample weighted by the pixels it stands for (the sphere's normals
// about the half vector, d(omega_N) = sin(theta_h) d(theta_h) d(phi_d), foreshortened by cos(theta_v)), one in total
// per frame. Views past 80 degrees (the frame's rim) and mirror-image phi_d (an isotropic BRDF's) are left out.
// OutFrames: how many of the frames hold any measured sample.
TArray<FSample> Samples(const FMerl &Merl, const TArray<double> &Angles, double Tau, int32 *OutFrames = nullptr) {
  constexpr int32 Rings = 40, Spokes = 24;
  const double MinCosV = FMath::Cos(FMath::DegreesToRadians(80.0));
  TArray<FSample> Out;
  for (const double Angle : Angles) {
    const double Td = FMath::DegreesToRadians(Angle) / 2;
    const int32 First = Out.Num();
    double Total = 0;
    for (int32 I = 0; I < Rings; ++I) {
      const double U = (I + 0.5) / Rings, Th = U * U * HALF_PI, DTh = 2 * U / Rings * HALF_PI;
      const FVector3d H(FMath::Sin(Th), 0, FMath::Cos(Th));
      for (int32 J = 0; J < Spokes; ++J) {
        const double Pd = PI * (J + 0.5) / Spokes;
        const FVector3d D(FMath::Sin(Td) * FMath::Cos(Pd), FMath::Sin(Td) * FMath::Sin(Pd), FMath::Cos(Td));
        const FVector3d L(D.X * FMath::Cos(Th) + D.Z * FMath::Sin(Th), D.Y, -D.X * FMath::Sin(Th) + D.Z * FMath::Cos(Th));
        const FVector3d V = H * (2 * (L | H)) - L;
        FVector3d F;
        if (L.Z <= 0 || V.Z < MinCosV || !Merl.Eval(L, V, F)) {
          continue;
        }
        Total += Out.Add_GetRef(FSample{L, V, Compress(F, L.Z, Tau), L.Z, V.Z * FMath::Sin(Th) * DTh}).Weight;
      }
    }
    for (int32 I = First; I < Out.Num(); ++I) {
      Out[I].Weight = FMath::Sqrt(Out[I].Weight / Total); // the residual's factor: its square sums to 1 over the frame
    }
    if (OutFrames && Out.Num() > First) {
      ++*OutFrames;
    }
  }
  return Out;
}

// Residuals r (3 per sample, weighted) and the cost 0.5 |r|^2.
double Residuals(const TArray<FSample> &S, const FSlab &Slab, double Tau, const FShading &Sh, TArray<double> &R) {
  R.SetNumUninitialized(3 * S.Num());
  double Cost = 0;
  for (int32 I = 0; I < S.Num(); ++I) {
    const FVector3d D = (Compress(EvalSlab(Slab, S[I].L, S[I].V, Sh), S[I].CosI, Tau) - S[I].Target) * S[I].Weight;
    R[3 * I] = D.X;
    R[3 * I + 1] = D.Y;
    R[3 * I + 2] = D.Z;
    Cost += D.SquaredLength();
  }
  return 0.5 * Cost;
}

struct FRun {
  FParams X;
  double Cost = TNumericLimits<double>::Max();
  int32 Iterations = 0;
};

FRun Marquardt(const TArray<FSample> &S, FParams X, double Tau, const FShading &Sh, int32 MaxIterations) {
  TArray<double> R, Rp;
  FRun Run;
  double Cost = Residuals(S, ToSlab(X, Sh), Tau, Sh, R), Lambda = 1e-2;
  const int32 M = R.Num();
  TArray<double> J; // M x Params, column-major
  J.SetNumUninitialized(M * Params);
  for (int32 It = 0; It < MaxIterations; ++It) {
    Run.Iterations = It + 1;
    // Forward differences in the unconstrained parameters.
    for (int32 P = 0; P < Params; ++P) {
      constexpr double H = 1e-5;
      FParams Xp = X;
      Xp[P] += H;
      Residuals(S, ToSlab(Xp, Sh), Tau, Sh, Rp);
      for (int32 I = 0; I < M; ++I) {
        J[P * M + I] = (Rp[I] - R[I]) / H;
      }
    }
    TStaticArray<double, Params * Params> JtJ{};
    FParams Jtr;
    for (int32 A = 0; A < Params; ++A) {
      double Grad = 0;
      for (int32 I = 0; I < M; ++I) {
        Grad += J[A * M + I] * R[I];
      }
      Jtr[A] = -Grad;
      for (int32 B = 0; B <= A; ++B) {
        double V = 0;
        for (int32 I = 0; I < M; ++I) {
          V += J[A * M + I] * J[B * M + I];
        }
        JtJ[A * Params + B] = JtJ[B * Params + A] = V;
      }
    }
    bool bStepped = false;
    for (int32 Try = 0; Try < 12 && !bStepped; ++Try) {
      TStaticArray<double, Params * Params> A = JtJ;
      for (int32 P = 0; P < Params; ++P) {
        A[P * Params + P] += Lambda * FMath::Max(JtJ[P * Params + P], 1e-9); // Marquardt's scaling
      }
      FParams Step;
      if (CholeskySolve<Params>(A, Jtr, Step)) {
        FParams Xn = X;
        for (int32 P = 0; P < Params; ++P) {
          Xn[P] = FMath::Clamp(Xn[P] + Step[P], -14.0, 14.0);
        }
        const double Next = Residuals(S, ToSlab(Xn, Sh), Tau, Sh, Rp);
        if (Next < Cost) {
          const bool bConverged = Cost - Next < 1e-9 * Cost;
          X = Xn;
          Cost = Next;
          R = Rp;
          Lambda = FMath::Max(Lambda / 3, 1e-9);
          bStepped = true;
          if (bConverged) {
            Run.X = X;
            Run.Cost = Cost;
            return Run;
          }
          continue;
        }
      }
      Lambda *= 4;
    }
    if (!bStepped) {
      break;
    }
  }
  Run.X = X;
  Run.Cost = Cost;
  return Run;
}
} // namespace LookDevFit

double Error(const FMerl &Merl, const FSlab &Slab, const TArray<double> &Angles, double Tau, const FShading &Sh, int32 *OutSamples) {
  int32 Frames = 0;
  const TArray<LookDevFit::FSample> S = LookDevFit::Samples(Merl, Angles, Tau, &Frames);
  if (OutSamples) {
    *OutSamples = S.Num();
  }
  if (S.IsEmpty()) {
    return 0; // no sample to measure: OutSamples 0 says so
  }
  TArray<double> R;
  // Weighted RMS over the pixels of the frames measured: each such frame's weights square-sum to 1.
  return FMath::Sqrt(2 * LookDevFit::Residuals(S, Slab, Tau, Sh, R) / (3.0 * Frames));
}

bool FramesMeasured(const FMerl &Merl, const TArray<double> &Angles, double Tau, const TCHAR *Field, FString &OutWhy) {
  for (const double Angle : Angles) {
    const TArray<LookDevFit::FSample> S = LookDevFit::Samples(Merl, TArray<double>{Angle}, Tau);
    if (S.IsEmpty()) {
      OutWhy = FString::Printf(TEXT("%s: the measurement holds no sample at %g degrees (its theta_d = %g slice), so nothing there can be fitted or judged"), Field, Angle,
                               Angle / 2);
      return false;
    }
    for (const LookDevFit::FSample &One : S) {
      if (!FMath::IsFinite(One.Target.X) || !FMath::IsFinite(One.Target.Y) || !FMath::IsFinite(One.Target.Z)) {
        OutWhy = FString::Printf(TEXT("%s: at %g degrees a sample of the measurement compressed at tau %g is not a finite number (too large for that tau)"), Field, Angle, Tau);
        return false;
      }
    }
  }
  return true;
}

bool Fit(const FMerl &Merl, const FFitOptions &Options, FFitReport &Out, FString &OutWhy) {
  using namespace LookDevFit;
  const double Start = FPlatformTime::Seconds();
  if (Options.Tau <= 0 || Options.TrainAngles.IsEmpty() || Options.MaxIterations < 1) {
    OutWhy = TEXT("the fit needs tau > 0, at least one training elevation and one iteration");
    return false;
  }
  int32 TrainFrames = 0;
  const TArray<FSample> S = Samples(Merl, Options.TrainAngles, Options.Tau, &TrainFrames);
  if (S.Num() < 4 * Params) {
    OutWhy = FString::Printf(TEXT("only %d measured samples at the training elevations"), S.Num());
    return false;
  }
  // Starts: dielectric and metallic, sharp and broad, with and without haze (where the GBuffer keeps it).
  TArray<FSlab> Starts;
  for (const double F0 : {0.04, 0.6}) {
    for (const double Rough : {0.12, 0.4}) {
      for (const double Haze : Options.Shading.GBuffer == EGBuffer::Blendable ? TArray<double>{0.0} : TArray<double>{0.02, 0.4}) {
        FSlab Slab;
        Slab.Diffuse = FVector3d(F0 > 0.5 ? 0.05 : 0.3);
        Slab.F0 = FVector3d(F0);
        Slab.F90 = FVector3d(0.95);
        Slab.Roughness = Rough;
        Slab.HazeWeight = Haze;
        Slab.HazeRoughness = FMath::Min(1.0, Rough * 3);
        Starts.Add(Slab);
      }
    }
  }
  TArray<FRun> Runs;
  Runs.SetNum(Starts.Num());
  ParallelFor(Starts.Num(), [&](int32 I) { Runs[I] = Marquardt(S, FromSlab(Starts[I]), Options.Tau, Options.Shading, Options.MaxIterations); });
  int32 Best = 0;
  for (int32 I = 1; I < Runs.Num(); ++I) {
    // Also past a first start whose cost is no number, which nothing compares less than.
    Best = FMath::IsFinite(Runs[I].Cost) && !(Runs[Best].Cost <= Runs[I].Cost) ? I : Best;
  }
  // A cost that is not a finite number at every start (a measurement too large for tau) took no step from where it
  // began: there is no fit to keep.
  if (!FMath::IsFinite(Runs[Best].Cost)) {
    OutWhy = FString::Printf(TEXT("the fit's cost is not a finite number from any start (tau %g against the measurement's largest samples); nothing was fitted"), Options.Tau);
    return false;
  }
  Out.Slab = ToSlab(Runs[Best].X, Options.Shading);
  Out.Samples = S.Num();
  Out.Iterations = Runs[Best].Iterations;
  Out.Starts = Starts.Num();
  Out.TrainError = FMath::Sqrt(2 * Runs[Best].Cost / (3.0 * TrainFrames));
  Out.HeldOutError = Error(Merl, Out.Slab, Options.HeldOutAngles, Options.Tau, Options.Shading, &Out.HeldOutSamples);
  Out.Seconds = FPlatformTime::Seconds() - Start;
  return true;
}
} // namespace McpLookDev
