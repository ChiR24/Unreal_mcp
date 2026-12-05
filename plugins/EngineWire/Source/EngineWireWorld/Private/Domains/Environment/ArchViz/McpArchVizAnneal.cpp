// Copyright (c) 2025 EngineWire Contributors
// The views' second stage (plan E1, continuous): the solver's poses sit on a grid of spots and 16 headings; annealing
// moves them off it against the coverage the traces measure (McpArchViz.h Anneal).
#include "Domains/Environment/ArchViz/McpArchViz.h"

#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "Math/RandomStream.h"

namespace McpArchViz {
namespace {
int32 Union(const TArray<TBitArray<>> &Sets) {
  if (Sets.Num() == 0) {
    return 0;
  }
  TBitArray<> Covered(false, Sets[0].Num());
  for (const TBitArray<> &Set : Sets) {
    Covered.CombineWithBitwiseOR(Set, EBitwiseOperatorFlags::MaxSize);
  }
  return Covered.CountSetBits();
}
} // namespace

bool FStand::Clear(UWorld &World, const FVector &Eye, const TArray<AActor *> &Ignore) const {
  FCollisionQueryParams Params(SCENE_QUERY_STAT(McpArchVizSpot), true);
  Params.AddIgnoredActors(Ignore);
  FHitResult Hit;
  for (int32 Dir = 0; Dir < 8; ++Dir) {
    if (World.LineTraceSingleByChannel(Hit, Eye, Eye + FRotator(0, Dir * 45.0, 0).Vector() * ClearanceCm, ECC_Visibility, Params)) {
      return false;
    }
  }
  return World.LineTraceSingleByChannel(Hit, Eye, Eye - FVector(0, 0, 1000), ECC_Visibility, Params) && Hit.Distance >= EyeMinCm &&
         Hit.Distance <= EyeMaxCm;
}

TBitArray<> Framed(UWorld &World, const FPose &Pose, const FLens &Lens, const TArray<FVector> &Points, const TArray<AActor *> &Ignore) {
  TBitArray<> Out(false, Points.Num());
  for (int32 S = 0; S < Points.Num(); ++S) {
    Out[S] = InFrustum(Pose.Eye, Pose.Yaw, Lens, Points[S], 30.0) && Sees(World, Pose.Eye, Points[S], Ignore);
  }
  return Out;
}

FAnnealed Anneal(UWorld &World, const McpInterior::FRoom &Room, const FStand &Stand, const FLens &Lens, const TArray<FVector> &Points,
                 const TArray<AActor *> &Ignore, double GridCm, int32 Least, int32 MinGain, double SeparationCm, double SeparationDeg, int32 Steps,
                 int32 Seed, TArray<FPose> &InOutPoses, TArray<TBitArray<>> &InOutSets) {
  FAnnealed Out;
  Out.Before = Out.After = Union(InOutSets);
  if (InOutPoses.Num() == 0 || Steps <= 0) {
    return Out;
  }
  FRandomStream Random(Seed);
  const FVector2D Lo = Room.Min + FVector2D(Stand.ClearanceCm), Hi = Room.Max - FVector2D(Stand.ClearanceCm);
  const double T0 = FMath::Max(MinGain, 1), Reach = 0.5 * FMath::Max(GridCm, 5.0), Turn = 0.5 * 360.0 / 16;
  TArray<FPose> Poses = InOutPoses;
  TArray<TBitArray<>> Sets = InOutSets;
  int32 Current = Out.Before;
  for (int32 K = 0; K < Steps; ++K) {
    const double Fall = double(K) / Steps, T = T0 * FMath::Pow(0.01, Fall), Shrink = FMath::Max(1.0 - Fall, 0.1);
    const int32 I = Random.RandHelper(Poses.Num());
    FPose Try = Poses[I];
    Try.Eye.X = FMath::Clamp(Try.Eye.X + Random.FRandRange(-Reach, Reach) * Shrink, Lo.X, Hi.X);
    Try.Eye.Y = FMath::Clamp(Try.Eye.Y + Random.FRandRange(-Reach, Reach) * Shrink, Lo.Y, Hi.Y);
    Try.Yaw = FRotator::ClampAxis(Try.Yaw + Random.FRandRange(-Turn, Turn) * Shrink);
    ++Out.Steps;
    bool bApart = true;
    for (int32 J = 0; J < Poses.Num() && bApart; ++J) {
      bApart = J == I || FVector::Dist(Try.Eye, Poses[J].Eye) >= SeparationCm ||
               FMath::Abs(FMath::FindDeltaAngleDegrees(Try.Yaw, Poses[J].Yaw)) >= SeparationDeg;
    }
    if (!bApart || !Stand.Clear(World, Try.Eye, Ignore)) {
      continue;
    }
    TBitArray<> Set = Framed(World, Try, Lens, Points, Ignore);
    if (Set.CountSetBits() < FMath::Max(Least, 1)) {
      continue;
    }
    Swap(Sets[I], Set);
    const int32 Next = Union(Sets);
    if (Next >= Current || Random.FRand() < FMath::Exp((Next - Current) / T)) {
      Poses[I] = Try;
      Current = Next;
      ++Out.Accepted;
      if (Current > Out.After) {
        Out.After = Current;
        InOutPoses = Poses;
        InOutSets = Sets;
      }
    } else {
      Swap(Sets[I], Set);
    }
  }
  return Out;
}
} // namespace McpArchViz
