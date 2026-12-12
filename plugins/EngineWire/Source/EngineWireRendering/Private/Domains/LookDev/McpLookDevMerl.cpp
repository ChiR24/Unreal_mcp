// Copyright (c) 2025 EngineWire Contributors
// The MERL measurement read and looked up (McpLookDev.h): the file is three 32-bit sizes (90, 90, 180) and then every
// red sample, every green and every blue as 64-bit floats, each channel's published scale (1, 1.15 and 1.66, over
// 1500) applied on lookup, trilinear between bin centres. The lookup is Rusinkiewicz's change of variables (1998): the half vector's polar angle, and
// the light's direction in the frame that turns the half vector to the pole.
#include "Domains/LookDev/McpLookDev.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace McpLookDev {
namespace LookDevMerl {
constexpr int32 ThetaH = 90, ThetaD = 90, PhiD = 180, Samples = ThetaH * ThetaD * PhiD;
constexpr double Scale[3] = {1.0 / 1500.0, 1.15 / 1500.0, 1.66 / 1500.0};
// The database's angles in double precision: the engine's PI and HALF_PI are floats, 3e-8 off, which moved a slice at a
// bin's centre (85 degrees: theta_d 42.5) 2e-6 of a bin off it and read the neighbouring bin too.
constexpr double Pi = 3.141592653589793238462643383279502884, HalfPi = Pi / 2;
constexpr int64 Expected = 3 * sizeof(int32) + 3 * int64(Samples) * sizeof(double);
FString NotMerl(const FString &Path) {
  return FString::Printf(TEXT("%s is not a MERL BRDF (90 x 90 x 180 samples of three channels: %lld bytes)"), *Path, static_cast<int64>(Expected));
}
} // namespace LookDevMerl

bool FMerl::Load(const FString &Path, FString &OutWhy) {
  using namespace LookDevMerl;
  // Its size asked of the file opened, before anything is read: a file of another size is no measurement, however
  // large, and is never read into memory.
  const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path));
  if (!Reader) {
    OutWhy = FString::Printf(TEXT("cannot read %s"), *Path);
    return false;
  }
  if (Reader->TotalSize() != Expected) {
    OutWhy = NotMerl(Path);
    return false;
  }
  TArray<uint8> Bytes;
  Bytes.SetNumUninitialized(static_cast<int32>(Expected));
  Reader->Serialize(Bytes.GetData(), Expected);
  if (!Reader->Close()) {
    OutWhy = FString::Printf(TEXT("cannot read %s"), *Path);
    return false;
  }
  return Read(Bytes, Path, OutWhy);
}

bool FMerl::Read(TConstArrayView<uint8> Bytes, const FString &Path, FString &OutWhy) {
  using namespace LookDevMerl;
  int32 Dims[3] = {0, 0, 0};
  if (Bytes.Num() >= 12) {
    FMemory::Memcpy(Dims, Bytes.GetData(), sizeof(Dims));
  }
  if (Bytes.Num() != Expected || Dims[0] != ThetaH || Dims[1] != ThetaD || Dims[2] != PhiD) {
    OutWhy = NotMerl(Path);
    return false;
  }
  TArray<double> Loaded;
  Loaded.SetNumUninitialized(3 * Samples);
  FMemory::Memcpy(Loaded.GetData(), Bytes.GetData() + 12, 3 * int64(Samples) * sizeof(double));
  // A negative sample is the database's mark for one not measured (Eval leaves it out); one that is not a finite number
  // would reach the fit as an infinite cost and be kept as a fitted slab.
  for (int32 I = 0; I < Loaded.Num(); ++I) {
    if (!FMath::IsFinite(Loaded[I])) {
      OutWhy = FString::Printf(TEXT("%s holds a sample that is not a finite number (channel %d, sample %d)"), *Path, I / Samples, I % Samples);
      return false;
    }
  }
  Data = MoveTemp(Loaded);
  MaterialName = FPaths::GetBaseFilename(Path);
  return true;
}

bool FMerl::Eval(const FVector3d &L, const FVector3d &V, FVector3d &Out) const {
  using namespace LookDevMerl;
  Out = FVector3d::ZeroVector;
  if (Data.Num() != 3 * Samples || L.Z <= 0 || V.Z <= 0) {
    return false;
  }
  const FVector3d H = (L + V).GetSafeNormal();
  const double Th = FMath::Acos(FMath::Clamp(H.Z, -1.0, 1.0)), Ph = FMath::Atan2(H.Y, H.X);
  // The light's direction with the half vector turned to the pole: about z by -phi_h, then about y by -theta_h.
  const double Cz = FMath::Cos(-Ph), Sz = FMath::Sin(-Ph), Cy = FMath::Cos(-Th), Sy = FMath::Sin(-Th);
  const FVector3d A(L.X * Cz - L.Y * Sz, L.X * Sz + L.Y * Cz, L.Z);
  const FVector3d D(A.X * Cy + A.Z * Sy, A.Y, -A.X * Sy + A.Z * Cy);
  const double Td = FMath::Acos(FMath::Clamp(D.Z, -1.0, 1.0));
  double Pd = FMath::Atan2(D.Y, D.X);
  Pd = Pd < 0 ? Pd + Pi : Pd; // reciprocity: phi_d and phi_d + pi are one sample
  // Trilinear between bin centres: theta_h on a square-root scale (dense near the specular peak), theta_d and phi_d
  // linear, phi_d periodic over half a turn; corners the database marks missing are left out and the rest renormalised.
  const double Uh = FMath::Clamp(FMath::Sqrt(FMath::Max(0.0, Th) / HalfPi) * ThetaH - 0.5, 0.0, ThetaH - 1.0);
  const double Ud = FMath::Clamp(Td / HalfPi * ThetaD - 0.5, 0.0, ThetaD - 1.0);
  const double Up = Pd / Pi * PhiD - 0.5;
  const int32 H0 = FMath::Min(int32(Uh), ThetaH - 2), D0 = FMath::Min(int32(Ud), ThetaD - 2), P0 = FMath::FloorToInt(Up);
  const double Fh = Uh - H0, Fd = Ud - D0, Fp = Up - P0;
  double Weight = 0;
  for (int32 K = 0; K < 8; ++K) {
    const int32 Ih = H0 + (K & 1), Id = D0 + ((K >> 1) & 1), Ip = ((P0 + (K >> 2)) % PhiD + PhiD) % PhiD;
    const double W = ((K & 1) ? Fh : 1 - Fh) * (((K >> 1) & 1) ? Fd : 1 - Fd) * ((K >> 2) ? Fp : 1 - Fp);
    const int32 I = Ip + PhiD * (Id + ThetaD * Ih);
    if (W <= 0 || Data[I] < 0 || Data[Samples + I] < 0 || Data[2 * Samples + I] < 0) {
      continue; // not measured
    }
    for (int32 C = 0; C < 3; ++C) {
      Out[C] += W * Data[C * Samples + I] * Scale[C];
    }
    Weight += W;
  }
  if (Weight < 0.25) {
    Out = FVector3d::ZeroVector;
    return false; // mostly unmeasured here
  }
  Out /= Weight;
  return true;
}
FIntPoint FMerl::ThetaDBins(double LightAngle, double Spread) {
  using namespace LookDevMerl;
  // Eval's theta_d coordinate for the slice; a weight under a millionth (a bin centre up to rounding) is no read. The
  // bins rise with the angle, so a span reads from its least angle's first bin to its greatest angle's last.
  const auto Bins = [](double Angle) {
    const double Ud = FMath::Clamp(Angle / 2 / 90.0 * ThetaD - 0.5, 0.0, ThetaD - 1.0);
    const int32 Nearest = FMath::RoundToInt32(Ud);
    if (FMath::Abs(Ud - Nearest) < 1e-6) {
      return FIntPoint(Nearest, Nearest);
    }
    const int32 D0 = FMath::Min(int32(Ud), ThetaD - 2);
    return FIntPoint(D0, D0 + 1);
  };
  return FIntPoint(Bins(FMath::Max(0.0, LightAngle - Spread)).X, Bins(LightAngle + Spread).Y);
}

void FMerl::Tabulate(TFunctionRef<FVector3d(const FVector3d &L, const FVector3d &V)> Brdf, const FString &Name) {
  using namespace LookDevMerl;
  Data.SetNumUninitialized(3 * Samples);
  for (int32 Ih = 0; Ih < ThetaH; ++Ih) {
    const double Th = FMath::Square((Ih + 0.5) / ThetaH) * HalfPi;
    for (int32 Id = 0; Id < ThetaD; ++Id) {
      const double Td = (Id + 0.5) / ThetaD * HalfPi;
      for (int32 Ip = 0; Ip < PhiD; ++Ip) {
        const double Pd = (Ip + 0.5) / PhiD * Pi;
        // The light in the half vector's frame, turned back by theta_h about y (phi_h = 0); the view its mirror about H.
        const FVector3d D(FMath::Sin(Td) * FMath::Cos(Pd), FMath::Sin(Td) * FMath::Sin(Pd), FMath::Cos(Td));
        const FVector3d L(D.X * FMath::Cos(Th) + D.Z * FMath::Sin(Th), D.Y, -D.X * FMath::Sin(Th) + D.Z * FMath::Cos(Th));
        const FVector3d H(FMath::Sin(Th), 0, FMath::Cos(Th));
        const FVector3d V = H * (2 * (L | H)) - L;
        const FVector3d F = L.Z > 0 && V.Z > 0 ? Brdf(L, V) : FVector3d(-1);
        const int32 I = Ip + PhiD * (Id + ThetaD * Ih);
        for (int32 C = 0; C < 3; ++C) {
          Data[C * Samples + I] = F[C] < 0 ? -1.0 : F[C] / Scale[C];
        }
      }
    }
  }
  MaterialName = Name;
}
} // namespace McpLookDev
