// Copyright (c) 2025 EngineWire Contributors
// A tube along a curve as a mesh, a radius at each of its points (McpHsShapes.h).

#include "HardSurface/Shapes/McpHsShapes.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpHardSurface
{
namespace TubeParts
{
struct FSample
{
	FVector3d At = FVector3d::ZeroVector;
	double Radius = 0.0;
	FVector3d Along = FVector3d::UnitZ(); // the way the tube runs here
	FVector3d Across = FVector3d::UnitX(); // where its ring begins, at right angles to that
};

// The curve through the points, sampled closely: a centripetal Catmull-Rom, which makes no loop between two points however
// unevenly they lie. The radius stays between the two of its stretch.
TArray<FSample> Curve(const FPart& Part)
{
	const int32 Num = Part.Points.Num();
	const auto Given = [&Part](int32 I)
	{
		FSample Out;
		Out.At = Part.Points[I];
		Out.Radius = Part.Radii.IsValidIndex(I) ? Part.Radii[I] : Part.Radius;
		return Out;
	};
	const auto Mix = [](const FSample& A, double KA, const FSample& B, double KB)
	{
		FSample Out;
		Out.At = A.At * KA + B.At * KB;
		Out.Radius = A.Radius * KA + B.Radius * KB;
		return Out;
	};
	const auto Through = [&](int32 I) // past an open end the curve runs straight on
	{
		return Part.bClosed ? Given((I + Num) % Num) : I < 0 ? Mix(Given(0), 2.0, Given(1), -1.0) : I >= Num ? Mix(Given(Num - 1), 2.0, Given(Num - 2), -1.0) : Given(I);
	};
	constexpr int32 PerStretch = 32;
	const bool bStraight = Num == 2 && !Part.bClosed;
	TArray<FSample> Out;
	for (int32 I = 0; I < (Part.bClosed ? Num : Num - 1); ++I)
	{
		const FSample P[4] = {Through(I - 1), Through(I), Through(I + 1), Through(I + 2)};
		double T[4] = {0.0, 0.0, 0.0, 0.0};
		for (int32 K = 1; K < 4; ++K) T[K] = T[K - 1] + FMath::Sqrt(FMath::Max((P[K].At - P[K - 1].At).Size(), 1e-9));
		for (int32 K = 0; K < (bStraight ? 1 : PerStretch); ++K)
		{
			const double X = FMath::Lerp(T[1], T[2], double(K) / PerStretch);
			const auto Between = [&](const FSample& A, const FSample& B, int32 From, int32 To) { return Mix(A, (T[To] - X) / (T[To] - T[From]), B, (X - T[From]) / (T[To] - T[From])); };
			const FSample First = Between(P[0], P[1], 0, 1), Second = Between(P[1], P[2], 1, 2), Third = Between(P[2], P[3], 2, 3);
			FSample& Made = Out.Add_GetRef(Between(Between(First, Second, 0, 2), Between(Second, Third, 1, 3), 1, 2));
			Made.Radius = FMath::Clamp(Made.Radius, FMath::Min(P[1].Radius, P[2].Radius), FMath::Max(P[1].Radius, P[2].Radius));
		}
	}
	if (!Part.bClosed) Out.Add(Given(Num - 1));
	return Out;
}

// Those of them the tube needs: none is left out where its curve or radius would be off by half the tolerance, or where it
// would turn too far at once to shade round.
TArray<FSample> Needed(const TArray<FSample>& Close, double Tolerance, double HardAngleDeg)
{
	const double Turn = FMath::Cos(FMath::DegreesToRadians(0.6 * HardAngleDeg));
	const auto Way = [&Close](int32 I) { return (Close[I + 1].At - Close[I].At).GetSafeNormal(); };
	const auto IsOnTheWay = [&](int32 From, int32 To)
	{
		const FSample &A = Close[From], &B = Close[To];
		const FVector3d Line = B.At - A.At;
		for (int32 K = From + 1; K < To; ++K)
		{
			const double Share = FMath::Clamp(((Close[K].At - A.At) | Line) / FMath::Max(Line.SizeSquared(), 1e-18), 0.0, 1.0);
			const double Off = FMath::Max((Close[K].At - A.At - Line * Share).Size(), FMath::Abs(Close[K].Radius - FMath::Lerp(A.Radius, B.Radius, Share)));
			if (Off > 0.5 * Tolerance) return false;
		}
		return (Way(From) | Way(To - 1)) >= Turn;
	};
	TArray<FSample> Out = {Close[0]};
	for (int32 At = 0; At < Close.Num() - 1;)
	{
		int32 Next = At + 1;
		while (Next + 1 < Close.Num() && IsOnTheWay(At, Next + 1)) ++Next;
		Out.Add(Close[Next]);
		At = Next;
	}
	return Out;
}

// A direction across the tube carried from one sample to the next without a twist (Wang et al. 2008, double reflection).
FVector3d Carry(const FVector3d& Across, const FSample& A, const FSample& B)
{
	const auto Mirror = [](const FVector3d& V, const FVector3d& Plane) { return Plane.SizeSquared() < 1e-18 ? V : V - Plane * (2.0 * (V | Plane) / Plane.SizeSquared()); };
	const FVector3d Step = B.At - A.At;
	return Mirror(Mirror(Across, Step), B.Along - Mirror(A.Along, Step));
}

struct FPlan
{
	TArray<FSample> Samples;
	int32 Sides = 0;
	int64 Triangles = 0;
};

bool IsRoundEnd(const FPart& Part, double Radius) { return !Part.bClosed && !Part.bFlatEnds && Radius > 0.0; }

FPlan Plan(const FPart& Part, double Tolerance, double HardAngleDeg)
{
	FPlan Out;
	Out.Samples = Needed(Curve(Part), Tolerance, HardAngleDeg);
	double Widest = 0.0;
	for (const FSample& Each : Out.Samples) Widest = FMath::Max(Widest, Each.Radius);
	Out.Sides = RoundSides(Widest, Tolerance, HardAngleDeg);
	int64 Bands = Out.Samples.Num() - (Part.bClosed ? 0 : 1), Fans = 0;
	for (const double End : {Out.Samples[0].Radius, Out.Samples.Last().Radius})
	{
		Bands += IsRoundEnd(Part, End) ? RoundRings(Out.Sides) : 0;
		Fans += Part.bClosed ? 0 : Part.bFlatEnds && End > 0.0 ? 1 : -1; // a point in place of a ring saves half a band
	}
	Out.Triangles = Out.Sides * (2 * Bands + Fans);
	return Out;
}
} // namespace TubeParts

int64 TubeTriangles(const FPart& Part, double Tolerance, double HardAngleDeg) { return Part.Points.Num() < 2 ? 0 : TubeParts::Plan(Part, Tolerance, HardAngleDeg).Triangles; }

McpSpatial::FMesh MakeTube(const FPart& Part, double Tolerance, double HardAngleDeg, FString& OutError)
{
	using namespace TubeParts;
	FPlan Made = Plan(Part, Tolerance, HardAngleDeg);
	TArray<FSample>& Samples = Made.Samples;
	const int32 Num = Samples.Num(), Sides = Made.Sides;
	for (int32 I = 0; I < Num; ++I)
	{
		const FVector3d In = I > 0 || Part.bClosed ? (Samples[I].At - Samples[(I + Num - 1) % Num].At).GetSafeNormal() : FVector3d::ZeroVector;
		const FVector3d Out = I < Num - 1 || Part.bClosed ? (Samples[(I + 1) % Num].At - Samples[I].At).GetSafeNormal() : FVector3d::ZeroVector;
		Samples[I].Along = (In + Out).GetSafeNormal();
	}
	const FVector3d Any = FMath::Abs(Samples[0].Along.Z) < 0.9 ? FVector3d::UnitZ() : FVector3d::UnitX();
	Samples[0].Across = (Any - Samples[0].Along * (Any | Samples[0].Along)).GetSafeNormal();
	for (int32 I = 1; I < Num; ++I) Samples[I].Across = Carry(Samples[I - 1].Across, Samples[I - 1], Samples[I]);
	// A ring that closes comes back turned by some angle: every sample takes its share of that.
	const FVector3d Back = Part.bClosed ? Carry(Samples.Last().Across, Samples.Last(), Samples[0]) : Samples[0].Across;
	const double Twist = FMath::Atan2((Back ^ Samples[0].Across) | Samples[0].Along, Back | Samples[0].Across);
	const auto Point = [&](int32 I, int32 Side, double Radius)
	{
		const FSample& At = Samples[I];
		const double Angle = 2.0 * UE_DOUBLE_PI * Side / Sides + Twist * I / Num;
		return At.At + (At.Across * FMath::Cos(Angle) + (At.Along ^ At.Across) * FMath::Sin(Angle)) * Radius;
	};
	for (int32 I = 0; I < (Part.bClosed ? Num : Num - 1); ++I)
	{
		const int32 J = (I + 1) % Num;
		const FVector3d Along = Samples[I].Along + Samples[J].Along;
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			if (((Point(J, Side, Samples[J].Radius) - Point(I, Side, Samples[I].Radius)) | Along) > 0.0) continue;
			OutError = FString::Printf(TEXT("the tube bends tighter than it is thick (%.1f) near (%.1f, %.1f, %.1f): a smaller radius there, or its points farther apart"),
				Samples[I].Radius, Samples[I].At.X, Samples[I].At.Y, Samples[I].At.Z);
			return McpSpatial::FMesh();
		}
	}
	FHsBuilder Build;
	TArray<TArray<int32>> Loops;
	const auto Ring = [&](int32 I, double Radius, double Ahead)
	{
		TArray<int32>& Loop = Loops.AddDefaulted_GetRef();
		for (int32 Side = 0; Side < Sides; ++Side) Loop.Add(Build.Vertex(Point(I, Side, Radius) + Samples[I].Along * Ahead));
	};
	const int32 Rings = RoundRings(Sides);
	const double First = Samples[0].Radius, Last = Samples.Last().Radius;
	for (int32 R = 0; R < Rings && IsRoundEnd(Part, First); ++R) Ring(0, First * FMath::Sin(0.5 * UE_DOUBLE_PI * R / Rings), -First * FMath::Cos(0.5 * UE_DOUBLE_PI * R / Rings));
	for (int32 I = 0; I < Num; ++I) Ring(I, Samples[I].Radius, 0.0);
	for (int32 R = Rings - 1; R >= 0 && IsRoundEnd(Part, Last); --R) Ring(Num - 1, Last * FMath::Sin(0.5 * UE_DOUBLE_PI * R / Rings), Last * FMath::Cos(0.5 * UE_DOUBLE_PI * R / Rings));
	for (int32 L = 0; L < Loops.Num() - (Part.bClosed ? 0 : 1); ++L)
	{
		const TArray<int32> &A = Loops[L], &B = Loops[(L + 1) % Loops.Num()];
		for (int32 I = 0; I < Sides; ++I) Build.Quad(A[I], A[(I + 1) % Sides], B[(I + 1) % Sides], B[I]);
	}
	if (Part.bFlatEnds && !Part.bClosed)
	{
		const int32 Foot = Build.Vertex(Samples[0].At), Head = Build.Vertex(Samples.Last().At);
		for (int32 I = 0; I < Sides; ++I)
		{
			Build.Tri(Foot, Loops[0][(I + 1) % Sides], Loops[0][I]);
			Build.Tri(Head, Loops.Last()[I], Loops.Last()[(I + 1) % Sides]);
		}
	}
	return Build.Finish();
}
} // namespace McpHardSurface
