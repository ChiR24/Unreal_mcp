// Copyright (c) 2025 EngineWire Contributors
//
// make_groom: strands grown on a surface. Each root is picked uniformly by area and lifted a hair off the surface;
// the strand leaves along the surface normal and turns toward straight down by Droop of the way at its tip, winds a
// curl around that path (none at the root), thins from root to tip, and is kept out of the body it grows on.

#include "Groom/McpGroom.h"

#include "Math/RandomStream.h"

namespace McpGroom
{
FStrands Grow(const FSurface& Roots, const FSurface* Body, const FGrowth& Growth)
{
	FRandomStream Random(Growth.Seed);
	FStrands Out;
	const int32 Count = FMath::Clamp(Growth.PointsPerStrand, 2, 64);
	const FVector3f Down(0.f, 0.f, -1.f);
	constexpr float Lift = 0.05f;  // cm above the surface
	for (int32 Strand = 0; Strand < Growth.Strands; ++Strand)
	{
		FVector3f Root, Normal;
		Roots.Sample(FVector3f(Random.FRand(), Random.FRand(), Random.FRand()), Root, Normal);
		Normal = Normal.IsNearlyZero() ? FVector3f(0.f, 0.f, 1.f) : Normal;
		const double Length = Growth.LengthCm * (1.0 + Growth.LengthJitter * (2.0 * Random.FRand() - 1.0));
		const float Segment = static_cast<float>(Length / (Count - 1));
		// The way the strand turns toward down; straight up or down picks a random way out.
		FVector3f Axis = FVector3f::CrossProduct(Normal, Down);
		if (Axis.SizeSquared() < 1e-6f)
		{
			const float Angle = Random.FRand() * 2.f * PI;
			Axis = FVector3f(FMath::Cos(Angle), FMath::Sin(Angle), 0.f);
		}
		Axis.Normalize();
		const float Turn = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector3f::DotProduct(Normal, Down), -1.f, 1.f)));
		const FVector3f Side = FVector3f::CrossProduct(Normal, Axis).GetSafeNormal();
		const float Phase = Random.FRand() * 2.f * PI;
		FVector3f Path = Root + Normal * Lift;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const float T = static_cast<float>(Index) / (Count - 1);
			if (Index > 0)
			{
				Path += Normal.RotateAngleAxis(Turn * static_cast<float>(Growth.Droop) * T, Axis) * Segment;
			}
			const float Angle = Phase + 2.f * PI * static_cast<float>(Growth.CurlTurns) * T;
			FVector3f Point = Path + (Axis * FMath::Cos(Angle) + Side * FMath::Sin(Angle)) * static_cast<float>(Growth.CurlRadiusCm) * FMath::SmoothStep(0.f, 0.2f, T);
			FVector3f Closest, Facing;
			if (Body && Index > 0 && Body->Nearest(Point, &Closest, &Facing) < Lift)
			{
				Point = Closest + Facing * Lift;
				Path = Point;
			}
			Out.Points.Add(Point);
			Out.Radius.Add(static_cast<float>(FMath::Lerp(Growth.RootWidthMm, Growth.TipWidthMm, static_cast<double>(T)) / 20.0));
		}
		Out.Counts.Add(Count);
	}
	return Out;
}
} // namespace McpGroom
