// Copyright (c) 2025 EngineWire Contributors
// The pure parts of ArchViz views: lens and exposure arithmetic, the frustum, room samples and spots, greedy coverage
// (CP-SAT's hint, McpArchVizSelect.cpp).
#include "Domains/Environment/ArchViz/McpArchViz.h"

namespace McpArchViz {
double FLens::FocalMm() const { return 0.5 * SensorWidthMm / FMath::Tan(FMath::DegreesToRadians(0.5 * HFovDeg)); }

double FLens::VFovDeg() const {
  return 2.0 * FMath::RadiansToDegrees(FMath::Atan(FMath::Tan(FMath::DegreesToRadians(0.5 * HFovDeg)) / Aspect));
}

bool InFrustum(const FVector &Cam, double YawDeg, const FLens &Lens, const FVector &P, double MinDistance) {
  const FVector D = P - Cam;
  const double Flat = FVector2D(D.X, D.Y).Size();
  if (D.Size() < MinDistance || Flat < 1e-6) {
    return false;
  }
  const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X));
  const double Off = FMath::Abs(FMath::FindDeltaAngleDegrees(YawDeg, Yaw));
  // Horizontal: the angle off the axis; vertical: the slope against the depth along the axis, as a flat image plane.
  const double Depth = Flat * FMath::Cos(FMath::DegreesToRadians(Off));
  return Off <= 0.5 * Lens.HFovDeg && Depth > 0.0 &&
         FMath::Abs(D.Z) / Depth <= FMath::Tan(FMath::DegreesToRadians(0.5 * Lens.VFovDeg()));
}

TArray<FVector> Samples(const McpInterior::FRoom &Room, double SpacingCm, double InsetCm) {
  TArray<FVector> Out;
  // The spacing asked, coarser in a big room so a side holds at most 100 samples: a hall of 5 cm samples never finished.
  const double Step = FMath::Max3(SpacingCm, 5.0, FMath::Max3(Room.Max.X - Room.Min.X, Room.Max.Y - Room.Min.Y, Room.Height) / 100.0);
  const FVector2D Min = Room.Min + FVector2D(InsetCm), Max = Room.Max - FVector2D(InsetCm);
  const int32 NX = FMath::Max(1, FMath::CeilToInt((Max.X - Min.X) / Step)), NY = FMath::Max(1, FMath::CeilToInt((Max.Y - Min.Y) / Step));
  const int32 NZ = FMath::Max(1, FMath::CeilToInt((Room.Height - 2.0 * InsetCm) / Step));
  for (int32 I = 0; I <= NX; ++I) {
    for (int32 J = 0; J <= NY; ++J) {
      Out.Add(FVector(FMath::Lerp(Min.X, Max.X, double(I) / NX), FMath::Lerp(Min.Y, Max.Y, double(J) / NY), Room.FloorZ + InsetCm));
    }
  }
  // The four walls, each a grid up to the ceiling, corners once.
  for (int32 K = 1; K <= NZ; ++K) {
    const double Z = Room.FloorZ + InsetCm + (Room.Height - 2.0 * InsetCm) * K / NZ;
    for (int32 I = 0; I < NX; ++I) {
      const double X = FMath::Lerp(Min.X, Max.X, double(I) / NX), X2 = FMath::Lerp(Min.X, Max.X, double(I + 1) / NX);
      Out.Add(FVector(X, Min.Y, Z));
      Out.Add(FVector(X2, Max.Y, Z));
    }
    for (int32 J = 0; J < NY; ++J) {
      const double Y = FMath::Lerp(Min.Y, Max.Y, double(J + 1) / NY), Y2 = FMath::Lerp(Min.Y, Max.Y, double(J) / NY);
      Out.Add(FVector(Min.X, Y, Z));
      Out.Add(FVector(Max.X, Y2, Z));
    }
  }
  return Out;
}

TArray<FVector> Spots(const McpInterior::FRoom &Room, double GridCm, double ClearanceCm, double EyeCm) {
  TArray<FVector> Out;
  const FVector2D Min = Room.Min + FVector2D(ClearanceCm), Max = Room.Max - FVector2D(ClearanceCm);
  if (Min.X > Max.X || Min.Y > Max.Y) {
    return Out;
  }
  // At most 64 spots a side, however big the room.
  const double Step = FMath::Max3(GridCm, 5.0, FMath::Max(Max.X - Min.X, Max.Y - Min.Y) / 64.0);
  const int32 NX = FMath::FloorToInt((Max.X - Min.X) / Step), NY = FMath::FloorToInt((Max.Y - Min.Y) / Step);
  // Centred, so the spots stand evenly off both walls.
  const FVector2D Start = (Min + Max) * 0.5 - FVector2D(NX, NY) * Step * 0.5;
  for (int32 I = 0; I <= NX; ++I) {
    for (int32 J = 0; J <= NY; ++J) {
      Out.Add(FVector(Start.X + I * Step, Start.Y + J * Step, Room.FloorZ + EyeCm));
    }
  }
  return Out;
}

TArray<int32> Greedy(const TArray<TBitArray<>> &Sets, int32 MaxPicks, int32 MinGain, const TArray<TArray<int32>> *Conflicts) {
  TArray<int32> Picks;
  if (Sets.Num() == 0) {
    return Picks;
  }
  TBitArray<> Covered(false, Sets[0].Num()), Barred(false, Sets.Num());
  while (Picks.Num() < MaxPicks) {
    int32 Best = INDEX_NONE, BestGain = 0;
    TBitArray<> Open = Covered;
    Open.BitwiseNOT();
    for (int32 Each = 0; Each < Sets.Num(); ++Each) {
      if (Barred[Each]) {
        continue;
      }
      const int32 Gain = TBitArray<>::BitwiseAND(Sets[Each], Open, EBitwiseOperatorFlags::MinSize).CountSetBits();
      if (Gain > BestGain) {
        Best = Each;
        BestGain = Gain;
      }
    }
    if (Best == INDEX_NONE || BestGain < FMath::Max(MinGain, 1)) {
      break;
    }
    Picks.Add(Best);
    Barred[Best] = true;
    for (const int32 Other : Conflicts && Conflicts->IsValidIndex(Best) ? (*Conflicts)[Best] : TArray<int32>()) {
      Barred[Other] = true;
    }
    Covered.CombineWithBitwiseOR(Sets[Best], EBitwiseOperatorFlags::MaxSize);
  }
  return Picks;
}

double ShutterFor(double Ev100, double FStop, double Iso) {
  // EV100 = log2(N^2 / t) - log2(ISO / 100)
  return FStop * FStop / FMath::Pow(2.0, Ev100 + FMath::Log2(Iso / 100.0));
}

double Ev100Of(double ShutterSeconds, double FStop, double Iso) {
  return FMath::Log2(FStop * FStop / FMath::Max(ShutterSeconds, 1e-9)) - FMath::Log2(FMath::Max(Iso, 1.0) / 100.0);
}
} // namespace McpArchViz
