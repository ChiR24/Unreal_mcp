// Copyright (c) 2025 EngineWire Contributors
// The outline of a plate or a turned profile, its corners rounded and its sides drawn in, and what fills it (McpHsShapes.h).

#include "HardSurface/Shapes/McpHsShapes.h"

#include "Algo/Reverse.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpHardSurface
{
namespace
{
double HsSignedArea(const TArray<FVector2d>& P)
{
	double Twice = 0.0;
	for (int32 I = 0; I < P.Num(); ++I) Twice += P[I] ^ P[(I + 1) % P.Num()];
	return 0.5 * Twice;
}

// Above zero where C lies to the left of the way from A to B.
double HsSide(const FVector2d& A, const FVector2d& B, const FVector2d& C) { return (B - A) ^ (C - A); }

// Whether two sides of a closed line cross. One that only touches another, or lies on it but for rounding, does not.
bool CrossesItself(const TArray<FVector2d>& P)
{
	const auto Apart = [](double One, double Other) { return FMath::Min(One, Other) < -1e-9 && FMath::Max(One, Other) > 1e-9; };
	for (int32 I = 0; I < P.Num(); ++I)
	{
		const FVector2d &A = P[I], &B = P[(I + 1) % P.Num()];
		for (int32 J = I + 2; J < P.Num() - (I == 0 ? 1 : 0); ++J)
		{
			const FVector2d &C = P[J], &D = P[(J + 1) % P.Num()];
			if (Apart(HsSide(A, B, C), HsSide(A, B, D)) && Apart(HsSide(C, D, A), HsSide(C, D, B))) return true;
		}
	}
	return false;
}

} // namespace

FOutline::FOutline(const TArray<FVector2d>& Polygon, double Radius, double Tolerance, double HardAngleDeg, double Deepest, bool bTurned)
{
	TArray<FVector2d> P;
	for (const FVector2d& Point : Polygon)
	{
		if (P.Num() == 0 || FVector2d::DistSquared(P.Last(), Point) > 1e-12) P.Add(Point);
	}
	while (P.Num() > 1 && FVector2d::DistSquared(P.Last(), P[0]) <= 1e-12) P.Pop();
	if (HsSignedArea(P) < 0.0) Algo::Reverse(P);
	const int32 Num = P.Num();
	const auto IsRounded = [&](const FCorner& Corner) { return Radius > 0.0 && FMath::Abs(Corner.Turn) > 1e-3 && !(bTurned && Corner.Point.X <= 1e-9); };
	TArray<double> Lengths;
	for (int32 I = 0; I < Num; ++I)
	{
		const FVector2d In = P[I] - P[(I + Num - 1) % Num], Out = P[(I + 1) % Num] - P[I];
		FCorner& Corner = Corners.AddDefaulted_GetRef();
		Corner.Point = P[I];
		Corner.In = In.GetSafeNormal();
		Corner.Out = Out.GetSafeNormal();
		Lengths.Add(Out.Size());
		Corner.Turn = FMath::Atan2(Corner.In ^ Corner.Out, Corner.In | Corner.Out); // above zero: it sticks out
		Corner.HalfTan = FMath::Tan(0.5 * FMath::Abs(Corner.Turn));
		const double Open = 1.0 + (Corner.In | Corner.Out);
		bSpike |= Open < 1e-3;
		Corner.Miter = Open < 1e-3 ? FVector2d::ZeroVector : FVector2d(-Corner.In.Y - Corner.Out.Y, Corner.In.X + Corner.Out.X) / Open;
	}
	for (int32 I = 0; I < Num; ++I)
	{
		FCorner& Corner = Corners[I];
		if (!IsRounded(Corner)) continue;
		// Two rounded corners share the side between them; one beside a sharp corner has it to itself.
		const int32 Before = (I + Num - 1) % Num;
		const double Room = FMath::Min(Lengths[Before] * (IsRounded(Corners[Before]) ? 0.5 : 0.98), Lengths[I] * (IsRounded(Corners[(I + 1) % Num]) ? 0.5 : 0.98));
		Corner.Radius = FMath::Min(Radius, Room / Corner.HalfTan);
		const double Widest = Corner.Radius + (Corner.Turn < 0.0 ? Deepest : 0.0); // an inner corner grows as the outline goes in
		Corner.Steps = FMath::Max(1, FMath::CeilToInt(FMath::Abs(Corner.Turn) * RoundSides(Widest, Tolerance, HardAngleDeg) / (2.0 * UE_DOUBLE_PI) - 1e-9));
	}
}

TArray<FVector2d> FOutline::At(double Depth) const
{
	TArray<FVector2d> Out;
	for (const FCorner& Corner : Corners)
	{
		const FVector2d Tip = Corner.Point + Corner.Miter * Depth;
		if (Corner.Steps == 0)
		{
			Out.Add(Tip);
			continue;
		}
		const double Left = Corner.Turn > 0.0 ? 1.0 : -1.0, Radius = Corner.RadiusAt(Depth);
		const FVector2d Start = Tip - Corner.In * (Radius * Corner.HalfTan), Middle = Start + FVector2d(-Corner.In.Y, Corner.In.X) * (Left * Radius);
		for (int32 I = 0; I <= Corner.Steps; ++I)
		{
			const double Turned = Corner.Turn * I / Corner.Steps, Sin = FMath::Sin(Turned), Cos = FMath::Cos(Turned);
			const FVector2d Arm = Start - Middle;
			Out.Add(Radius > 0.0 ? Middle + FVector2d(Arm.X * Cos - Arm.Y * Sin, Arm.X * Sin + Arm.Y * Cos) : Tip);
		}
	}
	return Out;
}

bool FOutline::Fits(double Depth) const
{
	for (int32 I = 0; I < Corners.Num(); ++I)
	{
		// What is left of a side has to hold what the roundings at its two ends take of it.
		const FCorner &A = Corners[I], &B = Corners[(I + 1) % Corners.Num()];
		const double Length = (B.Point + B.Miter * Depth - A.Point - A.Miter * Depth) | A.Out;
		if (Length <= 1e-9 || Length < A.RadiusAt(Depth) * A.HalfTan + B.RadiusAt(Depth) * B.HalfTan - 1e-9) return false;
	}
	return !CrossesItself(At(Depth));
}

double FOutline::Room(double Want) const
{
	if (bSpike || Fits(Want)) return bSpike ? 0.0 : Want;
	double Low = 0.0, High = Want;
	for (int32 I = 0; I < 30; ++I)
	{
		const double Middle = 0.5 * (Low + High);
		(Fits(Middle) ? Low : High) = Middle;
	}
	return 0.98 * Low;
}

bool FillPolygon(const TArray<FVector2d>& Polygon, TArray<FIntVector>& OutTriangles)
{
	if (CrossesItself(Polygon)) return false; // clipped all the same, a bow tie came out as two triangles, one of them face down
	// Ear clipping of a simple polygon, counter-clockwise; a point given twice in a row counts once.
	TArray<int32> Left;
	for (int32 I = 0; I < Polygon.Num(); ++I)
	{
		if (FVector2d::DistSquared(Polygon[I], Polygon[(I + Polygon.Num() - 1) % Polygon.Num()]) > 1e-18) Left.Add(I);
	}
	while (Left.Num() > 3)
	{
		int32 Ear = INDEX_NONE;
		for (int32 I = 0; I < Left.Num() && Ear == INDEX_NONE; ++I)
		{
			const int32 A = Left[(I + Left.Num() - 1) % Left.Num()], B = Left[I], C = Left[(I + 1) % Left.Num()];
			const FVector2d &PA = Polygon[A], &PB = Polygon[B], &PC = Polygon[C];
			const bool bOut = HsSide(PA, PB, PC) > 1e-12; // else it goes in, or straight on
			const bool bFree = bOut && !Left.ContainsByPredicate([&](int32 Q)
			{
				const FVector2d& X = Polygon[Q];
				return Q != A && Q != B && Q != C && HsSide(PA, PB, X) >= 0.0 && HsSide(PB, PC, X) >= 0.0 && HsSide(PC, PA, X) >= 0.0;
			});
			if (bFree) Ear = I, OutTriangles.Add(FIntVector(A, B, C));
		}
		if (Ear == INDEX_NONE) return false;
		Left.RemoveAt(Ear);
	}
	if (Left.Num() == 3) OutTriangles.Add(FIntVector(Left[0], Left[1], Left[2]));
	return Left.Num() == 3;
}
} // namespace McpHardSurface
