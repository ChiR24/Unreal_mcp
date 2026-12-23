// Copyright (c) 2025 EngineWire Contributors
// Hard-surface primitives as meshes: beveled boxes, cylinders, spheres and capsules.

#include "HardSurface/McpHardSurfaceBuilder.h"

namespace McpHardSurface
{
namespace
{
// The largest gap between a mesh and the exact surface of its part, sampled at every triangle's middle and edge
// middles (where a chord lies farthest from the arc it spans).
double MeasureChord(const McpSpatial::FMesh& Mesh, const FPart& Part)
{
	FInstance Dummy;
	double Worst = 0.0;
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		const FVector3d& A = Mesh.Positions[Mesh.Indices[3 * T]];
		const FVector3d& B = Mesh.Positions[Mesh.Indices[3 * T + 1]];
		const FVector3d& C = Mesh.Positions[Mesh.Indices[3 * T + 2]];
		for (const FVector3d& P : {(A + B + C) / 3.0, (A + B) * 0.5, (B + C) * 0.5, (C + A) * 0.5})
		{
			Worst = FMath::Max(Worst, FMath::Abs(PrimitiveDistance(Part, Dummy, P)));
		}
	}
	return Worst;
}

FVector3d Axis(int32 I, double V)
{
	FVector3d Out = FVector3d::ZeroVector;
	Out[I] = V;
	return Out;
}
} // namespace

int32 SegmentsFor(double Radius, double Tolerance)
{
	if (Radius <= 0.0) return 3;
	const double Tol = FMath::Clamp(Tolerance, 1e-6 * Radius, Radius);
	// Sagitta of a chord spanning angle 2*pi/n: r (1 - cos(pi/n)) <= tol.
	const double Half = FMath::Acos(FMath::Clamp(1.0 - Tol / Radius, -1.0, 1.0));
	return FMath::Clamp(FMath::CeilToInt(PI / FMath::Max(Half, 1e-6)), 8, 512);
}

int32 RoundSides(double Radius, double Tolerance, double HardAngleDeg)
{
	return FMath::Clamp(FMath::Max(SegmentsFor(Radius, Tolerance), static_cast<int32>(360.0 / FMath::Max(HardAngleDeg, 0.1)) + 1), 8, 512);
}

int32 RoundRings(int32 Sides)
{
	return FMath::Max(2, FMath::DivideAndRoundUp(Sides, 4));
}

void FillCornerProps(McpSpatial::FMesh& Mesh)
{
	Mesh.NumCornerProps = 9;
	Mesh.NormalProp = 0;
	Mesh.CornerProps.SetNumZeroed(Mesh.Indices.Num() * 9);
	if (Mesh.TriGroups.Num() != Mesh.NumTriangles()) Mesh.TriGroups.Init(0, Mesh.NumTriangles());
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		const FVector3d& A = Mesh.Positions[Mesh.Indices[3 * T]];
		const FVector3d N = ((Mesh.Positions[Mesh.Indices[3 * T + 1]] - A) ^ (Mesh.Positions[Mesh.Indices[3 * T + 2]] - A)).GetSafeNormal();
		for (int32 K = 0; K < 3; ++K)
		{
			double* Prop = &Mesh.CornerProps[(3 * T + K) * 9];
			Prop[0] = N.X;
			Prop[1] = N.Y;
			Prop[2] = N.Z;
			Prop[3] = Prop[4] = Prop[5] = Prop[6] = 1.0;
		}
	}
}

McpSpatial::FMesh MakeBox(const FVector3d& Size, double Bevel, double Tolerance, double& OutChord)
{
	const FVector3d B = Size * 0.5;
	const double R = FMath::Clamp(Bevel, 0.0, 0.999 * FMath::Min3(B.X, B.Y, B.Z));
	FHsBuilder Build;
	// Grid lines along each axis: the flat middle, and k cells across each rounded band placed at r tan(j * 45/k) so
	// each cell turns the same angle (a face carries half of each quarter-round it borders).
	const int32 K = R > 0.0 ? FMath::Max(1, FMath::CeilToInt(SegmentsFor(R, Tolerance) / 8.0)) : 0;
	TArray<double> Lines[3];
	for (int32 A = 0; A < 3; ++A)
	{
		const double Inner = B[A] - R;
		for (int32 J = K; J >= 1; --J) Lines[A].Add(J == K ? -B[A] : -(Inner + R * FMath::Tan(J * (PI / 4.0) / K)));
		Lines[A].Add(-Inner);
		if (Inner > 0.0) Lines[A].Add(Inner);
		for (int32 J = 1; J <= K; ++J) Lines[A].Add(J == K ? B[A] : Inner + R * FMath::Tan(J * (PI / 4.0) / K));
	}
	auto Place = [&](const FVector3d& V) {
		if (R <= 0.0) return V;
		const FVector3d Inner(FMath::Clamp(V.X, -(B.X - R), B.X - R), FMath::Clamp(V.Y, -(B.Y - R), B.Y - R), FMath::Clamp(V.Z, -(B.Z - R), B.Z - R));
		return Inner + (V - Inner).GetSafeNormal() * R;
	};
	for (int32 A = 0; A < 3; ++A)
	{
		const int32 U = (A + 1) % 3, W = (A + 2) % 3;
		for (const double Sign : {1.0, -1.0})
		{
			TArray<int32> Grid;
			const int32 NU = Lines[U].Num(), NW = Lines[W].Num();
			Grid.SetNum(NU * NW);
			for (int32 I = 0; I < NU; ++I)
			{
				for (int32 J = 0; J < NW; ++J)
				{
					const FVector3d V = Axis(A, Sign * B[A]) + Axis(U, Lines[U][I]) + Axis(W, Lines[W][J]);
					Grid[I * NW + J] = Build.Vertex(Place(V));
				}
			}
			for (int32 I = 0; I + 1 < NU; ++I)
			{
				for (int32 J = 0; J + 1 < NW; ++J)
				{
					const int32 P00 = Grid[I * NW + J], P10 = Grid[(I + 1) * NW + J], P11 = Grid[(I + 1) * NW + J + 1], P01 = Grid[I * NW + J + 1];
					// U x W = A: counter-clockwise from +A.
					if (Sign > 0.0) Build.Quad(P00, P10, P11, P01);
					else Build.Quad(P00, P01, P11, P10);
				}
			}
		}
	}
	McpSpatial::FMesh Mesh = Build.Finish();
	FPart Part;
	Part.Shape = EShape::Box;
	Part.Size = Size;
	Part.Bevel = R;
	OutChord = MeasureChord(Mesh, Part);
	return Mesh;
}

McpSpatial::FMesh MakeCylinder(double Radius, double Height, double Tolerance, double HardAngleDeg, double& OutChord)
{
	const int32 N = RoundSides(Radius, Tolerance, HardAngleDeg);
	const double H = Height * 0.5;
	FHsBuilder Build;
	TArray<int32> Bottom, Top;
	for (int32 I = 0; I < N; ++I)
	{
		const double T = 2.0 * PI * I / N;
		Bottom.Add(Build.Vertex(FVector3d(Radius * FMath::Cos(T), Radius * FMath::Sin(T), -H)));
		Top.Add(Build.Vertex(FVector3d(Radius * FMath::Cos(T), Radius * FMath::Sin(T), H)));
	}
	const int32 CB = Build.Vertex(FVector3d(0, 0, -H)), CT = Build.Vertex(FVector3d(0, 0, H));
	for (int32 I = 0; I < N; ++I)
	{
		const int32 J = (I + 1) % N;
		Build.Quad(Bottom[I], Bottom[J], Top[J], Top[I]);
		Build.Tri(CT, Top[I], Top[J]);
		Build.Tri(CB, Bottom[J], Bottom[I]);
	}
	McpSpatial::FMesh Mesh = Build.Finish();
	FPart Part;
	Part.Shape = EShape::Cylinder;
	Part.Radius = Radius;
	Part.Height = Height;
	OutChord = MeasureChord(Mesh, Part);
	return Mesh;
}

namespace
{
// A sphere band: rings of a sphere of Radius centred at Z0 (upper half) or Z1 (lower half), joined by a cylinder wall
// when the centres differ (a capsule), all in one builder.
McpSpatial::FMesh SphereLike(double Radius, double HalfCylinder, double Tolerance, double HardAngleDeg)
{
	const int32 N = RoundSides(Radius, Tolerance, HardAngleDeg);
	const int32 Rings = RoundRings(N); // rings per hemisphere
	FHsBuilder Build;
	TArray<TArray<int32>> Loops;
	// From the top pole down: the upper hemisphere's rings, then the lower one's.
	for (int32 Half = 0; Half < 2; ++Half)
	{
		const double Z0 = Half == 0 ? HalfCylinder : -HalfCylinder;
		for (int32 R = (Half == 0 ? 1 : 0); R <= Rings - (Half == 1 ? 1 : 0); ++R)
		{
			const double Phi = Half == 0 ? (PI / 2.0) * R / Rings : (PI / 2.0) * (1.0 + double(R) / Rings);
			if (Half == 1 && HalfCylinder <= 0.0 && R == 0) continue; // the equator is shared when there is no wall
			TArray<int32> Loop;
			for (int32 I = 0; I < N; ++I)
			{
				const double T = 2.0 * PI * I / N;
				Loop.Add(Build.Vertex(FVector3d(Radius * FMath::Sin(Phi) * FMath::Cos(T), Radius * FMath::Sin(Phi) * FMath::Sin(T), Z0 + Radius * FMath::Cos(Phi))));
			}
			Loops.Add(Loop);
		}
	}
	const int32 PoleTop = Build.Vertex(FVector3d(0, 0, HalfCylinder + Radius));
	const int32 PoleBottom = Build.Vertex(FVector3d(0, 0, -HalfCylinder - Radius));
	for (int32 I = 0; I < N; ++I)
	{
		const int32 J = (I + 1) % N;
		Build.Tri(PoleTop, Loops[0][I], Loops[0][J]);
		Build.Tri(PoleBottom, Loops.Last()[J], Loops.Last()[I]);
		for (int32 L = 0; L + 1 < Loops.Num(); ++L)
		{
			Build.Quad(Loops[L + 1][I], Loops[L + 1][J], Loops[L][J], Loops[L][I]);
		}
	}
	return Build.Finish();
}
} // namespace

McpSpatial::FMesh MakeSphere(double Radius, double Tolerance, double HardAngleDeg, double& OutChord)
{
	McpSpatial::FMesh Mesh = SphereLike(Radius, 0.0, Tolerance, HardAngleDeg);
	FPart Part;
	Part.Shape = EShape::Sphere;
	Part.Radius = Radius;
	OutChord = MeasureChord(Mesh, Part);
	return Mesh;
}

McpSpatial::FMesh MakeCapsule(double Radius, double Height, double Tolerance, double HardAngleDeg, double& OutChord)
{
	const double HalfCylinder = FMath::Max(0.0, Height * 0.5 - Radius);
	McpSpatial::FMesh Mesh = SphereLike(Radius, HalfCylinder, Tolerance, HardAngleDeg);
	FPart Part;
	Part.Shape = EShape::Capsule;
	Part.Radius = Radius;
	Part.Height = Height;
	OutChord = MeasureChord(Mesh, Part);
	return Mesh;
}
} // namespace McpHardSurface
