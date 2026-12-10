// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRig.h"

namespace McpAutoRig
{
bool BuildSolidGrid(const FSurface& Surface, const McpSpatial::FWindingNumber& Winding, int32 Resolution, FSolidGrid& Out, FString& OutError)
{
	FBox3d Bounds(ForceInit);
	for (const FVector3d& P : Surface.Positions) Bounds += P;
	if (!Bounds.IsValid || Surface.Triangles.Num() < 12)
	{
		OutError = TEXT("the mesh has no surface to enclose a solid");
		return false;
	}
	const FVector3d Size = Bounds.GetSize();
	const double Longest = Size.GetMax();
	if (Longest <= 0.0)
	{
		OutError = TEXT("the mesh is flat");
		return false;
	}
	Out.H = Longest / FMath::Clamp(Resolution, 8, 256);
	// Centres half a cell off the bounds: a grid aligned to them puts whole layers of centres exactly on the faces
	// of a boxy mesh, where the winding number is a coin flip at 0.5 and the solid comes out lopsided.
	Out.Dims = FIntVector(FMath::CeilToInt(Size.X / Out.H) + 4, FMath::CeilToInt(Size.Y / Out.H) + 4, FMath::CeilToInt(Size.Z / Out.H) + 4);
	Out.Origin = Bounds.Min - FVector3d(1.5 * Out.H);
	const int32 Total = Out.Dims.X * Out.Dims.Y * Out.Dims.Z;
	TArray<FVector3d> Centers;
	Centers.SetNumUninitialized(Total);
	for (int32 Z = 0; Z < Out.Dims.Z; ++Z)
		for (int32 Y = 0; Y < Out.Dims.Y; ++Y)
			for (int32 X = 0; X < Out.Dims.X; ++X)
			{
				const FIntVector C(X, Y, Z);
				Centers[Out.Linear(C)] = Out.Center(C);
			}
	TArray<double> W;
	W.SetNumZeroed(Total);
	Winding.QueryMany(Centers, W);
	Out.CellToUnknown.Init(INDEX_NONE, Total);
	Out.Cells.Reset();
	for (int32 Z = 0; Z < Out.Dims.Z; ++Z)
		for (int32 Y = 0; Y < Out.Dims.Y; ++Y)
			for (int32 X = 0; X < Out.Dims.X; ++X)
			{
				const FIntVector C(X, Y, Z);
				const int32 L = Out.Linear(C);
				// Either winding: Unreal's triangles turn the other way from the right-hand rule.
				if (FMath::Abs(W[L]) >= 0.5)
				{
					Out.CellToUnknown[L] = Out.Cells.Add(C);
				}
			}
	if (Out.Cells.Num() == 0)
	{
		OutError = FString::Printf(TEXT("no cell of a %d x %d x %d grid lies inside the mesh: it encloses nothing at this resolution"), Out.Dims.X, Out.Dims.Y, Out.Dims.Z);
		return false;
	}
	// Joined where the path between two centres stays inside: its midpoint inside the solid.
	const FIntVector Steps[3] = {FIntVector(1, 0, 0), FIntVector(0, 1, 0), FIntVector(0, 0, 1)};
	TArray<FIntVector> Pairs;
	TArray<FVector3d> Mid;
	for (int32 U = 0; U < Out.Cells.Num(); ++U)
	{
		for (const FIntVector& S : Steps)
		{
			const int32 V = Out.UnknownAt(Out.Cells[U] + S);
			if (V == INDEX_NONE) continue;
			Pairs.Add(FIntVector(U, V, 0));
			Mid.Add(Out.Center(Out.Cells[U]) + FVector3d(S.X, S.Y, S.Z) * (0.5 * Out.H));
		}
	}
	TArray<double> MidW;
	MidW.SetNumZeroed(Mid.Num());
	Winding.QueryMany(Mid, MidW);
	Out.Neighbours.SetNum(Out.Cells.Num());
	for (int32 I = 0; I < Pairs.Num(); ++I)
	{
		if (FMath::Abs(MidW[I]) < 0.5) continue;
		Out.Neighbours[Pairs[I].X].Add(Pairs[I].Y);
		Out.Neighbours[Pairs[I].Y].Add(Pairs[I].X);
	}
	return true;
}

namespace
{
// Felzenszwalb and Huttenlocher's 1D squared distance transform (lower envelope of parabolas), in place over F.
void Edt1D(TArray<double>& F, TArray<double>& D, TArray<int32>& V, TArray<double>& Zs)
{
	const int32 N = F.Num();
	D.SetNumUninitialized(N);
	V.SetNumUninitialized(N);
	Zs.SetNumUninitialized(N + 1);
	int32 K = 0;
	V[0] = 0;
	Zs[0] = -1e300;
	Zs[1] = 1e300;
	for (int32 Q = 1; Q < N; ++Q)
	{
		auto Meet = [&](int32 P) { return ((F[Q] + double(Q) * Q) - (F[P] + double(P) * P)) / (2.0 * Q - 2.0 * P); };
		double S = Meet(V[K]);
		while (S <= Zs[K])
		{
			--K; // Zs[0] is minus infinity, so this stops at the first parabola
			S = Meet(V[K]);
		}
		++K;
		V[K] = Q;
		Zs[K] = S;
		Zs[K + 1] = 1e300;
	}
	K = 0;
	for (int32 Q = 0; Q < N; ++Q)
	{
		while (Zs[K + 1] < Q) ++K;
		D[Q] = double(Q - V[K]) * (Q - V[K]) + F[V[K]];
	}
	F = D;
}
} // namespace

void DistanceToOutside(const FSolidGrid& Grid, TArray<double>& OutDistance)
{
	const FIntVector N = Grid.Dims;
	const double Inf = 1e20;
	TArray<double> G;
	G.SetNumUninitialized(N.X * N.Y * N.Z);
	for (int32 L = 0; L < G.Num(); ++L) G[L] = Grid.CellToUnknown[L] == INDEX_NONE ? 0.0 : Inf;
	TArray<double> F, D, Zs;
	TArray<int32> V;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const int32 Len = N[Axis];
		const int32 A1 = (Axis + 1) % 3, A2 = (Axis + 2) % 3;
		for (int32 I = 0; I < N[A1]; ++I)
		{
			for (int32 J = 0; J < N[A2]; ++J)
			{
				F.SetNumUninitialized(Len);
				FIntVector C;
				C[A1] = I;
				C[A2] = J;
				for (int32 Q = 0; Q < Len; ++Q)
				{
					C[Axis] = Q;
					F[Q] = G[Grid.Linear(C)];
				}
				Edt1D(F, D, V, Zs);
				for (int32 Q = 0; Q < Len; ++Q)
				{
					C[Axis] = Q;
					G[Grid.Linear(C)] = F[Q];
				}
			}
		}
	}
	OutDistance.SetNumUninitialized(Grid.Cells.Num());
	for (int32 U = 0; U < Grid.Cells.Num(); ++U) OutDistance[U] = FMath::Sqrt(G[Grid.Linear(Grid.Cells[U])]) * Grid.H;
}
} // namespace McpAutoRig
