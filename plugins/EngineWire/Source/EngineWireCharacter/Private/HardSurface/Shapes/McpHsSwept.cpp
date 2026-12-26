// Copyright (c) 2025 EngineWire Contributors
// Plates with rounded corners and rims, and profiles turned about an axis, as meshes (McpHsShapes.h).

#include "HardSurface/Shapes/McpHsShapes.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpHardSurface
{
namespace SweptParts
{
// The rings of a prism from its bottom up: how far in each is (X), and its height (Y).
TArray<FVector2d> Rings(const FPart& Part, const FOutline& Outline, double Tolerance, double HardAngleDeg)
{
	const double Half = 0.5 * Part.Height;
	const double Rim = Part.Bevel > 0.0 ? Outline.Room(FMath::Min(Part.Bevel, 0.49 * Part.Height)) : 0.0;
	if (Rim < 1e-6) return {FVector2d(0.0, -Half), FVector2d(0.0, Half)};
	// As fine as the tolerance asks, and so fine that a rim shades round.
	const int32 Steps = FMath::Max(FMath::DivideAndRoundUp(SegmentsFor(Rim, Tolerance), 4), FMath::CeilToInt(90.0 / (0.9 * HardAngleDeg)));
	TArray<FVector2d> Out;
	for (int32 I = -Steps; I <= Steps; ++I)
	{
		const double Angle = 0.5 * UE_DOUBLE_PI * FMath::Abs(I) / Steps;
		const FVector2d Ring(Rim * (1.0 - FMath::Cos(Angle)), Half - Rim + Rim * FMath::Sin(Angle));
		if (I <= 0) Out.Add(FVector2d(Ring.X, -Ring.Y));
		if (I >= 0) Out.Add(Ring);
	}
	return Out;
}

FOutline PlateOutline(const FPart& Part, double Tolerance, double HardAngleDeg) { return FOutline(Part.Profile, Part.CornerRadius, Tolerance, HardAngleDeg, Part.Bevel); }

TArray<FVector2d> TurnedOutline(const FPart& Part, double Tolerance, double HardAngleDeg)
{
	return FOutline(Part.Profile, Part.CornerRadius, Tolerance, HardAngleDeg, 0.0, true).At(0.0);
}

int32 TurnedSides(const TArray<FVector2d>& Profile, double Tolerance, double HardAngleDeg)
{
	double Widest = 0.0;
	for (const FVector2d& P : Profile) Widest = FMath::Max(Widest, P.X);
	return RoundSides(Widest, Tolerance, HardAngleDeg);
}

bool OnAxis(const FVector2d& P) { return P.X <= 1e-9; }

McpSpatial::FMesh MakePlate(const FPart& Part, double Tolerance, double HardAngleDeg, FString& OutError)
{
	const FOutline Outline = PlateOutline(Part, Tolerance, HardAngleDeg);
	const TArray<FVector2d> Heights = Rings(Part, Outline, Tolerance, HardAngleDeg);
	TArray<FIntVector> Cap;
	if (!FillPolygon(Outline.At(Heights[0].X), Cap))
	{
		OutError = TEXT("the profile crosses itself or encloses no area");
		return McpSpatial::FMesh();
	}
	FHsBuilder Build;
	TArray<TArray<int32>> Loops;
	for (const FVector2d& Height : Heights)
	{
		TArray<int32>& Loop = Loops.AddDefaulted_GetRef();
		for (const FVector2d& P : Outline.At(Height.X)) Loop.Add(Build.Vertex(FVector3d(P.X, P.Y, Height.Y)));
	}
	for (int32 L = 0; L + 1 < Loops.Num(); ++L)
	{
		for (int32 I = 0; I < Loops[L].Num(); ++I)
		{
			const int32 J = (I + 1) % Loops[L].Num();
			Build.Quad(Loops[L][I], Loops[L][J], Loops[L + 1][J], Loops[L + 1][I]);
		}
	}
	for (const FIntVector& T : Cap)
	{
		Build.Tri(Loops.Last()[T.X], Loops.Last()[T.Y], Loops.Last()[T.Z]);
		Build.Tri(Loops[0][T.Z], Loops[0][T.Y], Loops[0][T.X]);
	}
	return Build.Finish();
}

McpSpatial::FMesh MakeLathe(const FPart& Part, double Tolerance, double HardAngleDeg, FString& OutError)
{
	const TArray<FVector2d> Profile = TurnedOutline(Part, Tolerance, HardAngleDeg);
	TArray<FIntVector> Filled; // of no use to a turned shape, but a profile that crosses itself has none
	if (!FillPolygon(Profile, Filled))
	{
		OutError = TEXT("the profile crosses itself or encloses no area");
		return McpSpatial::FMesh();
	}
	const int32 Sides = TurnedSides(Profile, Tolerance, HardAngleDeg);
	FHsBuilder Build;
	TArray<TArray<int32>> Loops;
	for (const FVector2d& P : Profile)
	{
		TArray<int32>& Loop = Loops.AddDefaulted_GetRef();
		for (int32 I = 0; I < Sides; ++I)
		{
			const double Angle = 2.0 * UE_DOUBLE_PI * I / Sides;
			Loop.Add(Build.Vertex(FVector3d(OnAxis(P) ? 0.0 : P.X * FMath::Cos(Angle), OnAxis(P) ? 0.0 : P.X * FMath::Sin(Angle), P.Y)));
		}
	}
	for (int32 L = 0; L < Loops.Num(); ++L)
	{
		const int32 M = (L + 1) % Loops.Num();
		for (int32 I = 0; I < Sides && !(OnAxis(Profile[L]) && OnAxis(Profile[M])); ++I)
		{
			const int32 J = (I + 1) % Sides;
			Build.Quad(Loops[L][I], Loops[L][J], Loops[M][J], Loops[M][I]);
		}
	}
	return Build.Finish();
}
} // namespace SweptParts

McpSpatial::FMesh MakeSwept(const FPart& Part, double Tolerance, double HardAngleDeg, FString& OutError)
{
	if (Part.Shape == EShape::Tube) return MakeTube(Part, Tolerance, HardAngleDeg, OutError);
	return Part.Shape == EShape::Lathe ? SweptParts::MakeLathe(Part, Tolerance, HardAngleDeg, OutError) : SweptParts::MakePlate(Part, Tolerance, HardAngleDeg, OutError);
}

int64 SweptTriangles(const FPart& Part, double Tolerance, double HardAngleDeg)
{
	if (Part.Shape == EShape::Tube) return TubeTriangles(Part, Tolerance, HardAngleDeg);
	if (Part.Profile.Num() < 3) return 0;
	if (Part.Shape == EShape::Lathe)
	{
		// Each side of the profile makes a band of quads, a fan where one of its ends lies on the axis, nothing along it.
		const TArray<FVector2d> Profile = SweptParts::TurnedOutline(Part, Tolerance, HardAngleDeg);
		int64 Bands = 0;
		for (int32 I = 0; I < Profile.Num(); ++I) Bands += (SweptParts::OnAxis(Profile[I]) ? 0 : 1) + (SweptParts::OnAxis(Profile[(I + 1) % Profile.Num()]) ? 0 : 1);
		return Bands * SweptParts::TurnedSides(Profile, Tolerance, HardAngleDeg);
	}
	const FOutline Outline = SweptParts::PlateOutline(Part, Tolerance, HardAngleDeg);
	const int64 Points = Outline.At(0.0).Num(), Bands = SweptParts::Rings(Part, Outline, Tolerance, HardAngleDeg).Num() - 1;
	return FMath::Max<int64>(0, 2 * Points * Bands + 2 * (Points - 2));
}
} // namespace McpHardSurface
