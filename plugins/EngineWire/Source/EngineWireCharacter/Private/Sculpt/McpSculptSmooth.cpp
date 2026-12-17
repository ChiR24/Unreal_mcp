// Copyright (c) 2025 EngineWire Contributors

#include "Sculpt/McpSculpt.h"

#include "Async/ParallelFor.h"
#include "McpCharLoops.h"

namespace McpSculpt
{
TArray<TArray<int32>> Rings(const McpSpatial::FMesh& Mesh, const std::atomic<bool>* Stop)
{
	TArray<TArray<int32>> Out;
	Out.SetNum(Mesh.Positions.Num());
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		if (T % 65536 == 0 && Stop && Stop->load(std::memory_order_relaxed)) return {};
		for (int32 C = 0; C < 3; ++C)
		{
			const int32 A = Mesh.Indices[T * 3 + C], B = Mesh.Indices[T * 3 + (C + 1) % 3];
			Out[A].AddUnique(B);
			Out[B].AddUnique(A);
		}
	}
	return Out;
}

int32 UncrossSmoothing(McpSpatial::FMesh& Mesh, const TArray<FVector3d>& Extracted, const TArray<TArray<int32>>& Rings, double WeldTolerance, const std::atomic<bool>* Stop)
{
	TBitArray<> Back(false, Mesh.Positions.Num());
	int32 Restored = 0;
	for (;;)
	{
		if (Stop && Stop->load(std::memory_order_relaxed)) return Restored;
		// A stopped scan answers nothing: that is not "nothing crosses", so the flag is read again before the answer is used.
		const TArray<TPair<int32, int32>> Pairs = McpSpatial::CrossingTriangles(Mesh, WeldTolerance, 100000, Stop);
		if (Stop && Stop->load(std::memory_order_relaxed)) return Restored;
		const int32 Before = Restored;
		auto Restore = [&](int32 V)
		{
			if (Back[V]) return;
			Back[V] = true;
			Mesh.Positions[V] = Extracted[V];
			++Restored;
		};
		for (const TPair<int32, int32>& P : Pairs)
		{
			for (const int32 T : {P.Key, P.Value})
			{
				for (int32 C = 0; C < 3; ++C)
				{
					const int32 V = Mesh.Indices[T * 3 + C];
					Restore(V);
					for (const int32 N : Rings[V]) Restore(N);
				}
			}
		}
		// Nothing crosses, or every vertex of what still crosses is already back where the extraction put it.
		if (Pairs.IsEmpty() || Restored == Before) return Restored;
	}
}

void Smooth(TArray<FVector3d>& Positions, const TArray<TArray<int32>>& Rings, int32 Iterations, double Lambda, double Mu, const std::atomic<bool>* Stop)
{
	auto Stopped = [Stop]() { return Stop && Stop->load(std::memory_order_relaxed); };
	if (Iterations <= 0 || Stopped()) return;
	TArray<FVector3d> Next = Positions;
	// One Jacobi step x' = x + F (mean of the ring - x), every vertex from the same old positions.
	auto Step = [&](double F)
	{
		ParallelFor(Positions.Num(), [&](int32 V)
		{
			const TArray<int32>& Ring = Rings[V];
			if (Ring.Num() == 0)
			{
				Next[V] = Positions[V];
				return;
			}
			FVector3d Mean = FVector3d::ZeroVector;
			for (const int32 N : Ring) Mean += Positions[N];
			Mean /= double(Ring.Num());
			Next[V] = Positions[V] + (Mean - Positions[V]) * F;
		}, McpCharLoops::Flags());
		Swap(Positions, Next);
	};
	for (int32 I = 0; I < Iterations && !Stopped(); ++I)
	{
		Step(Lambda);
		if (Mu != 0.0 && !Stopped()) Step(Mu);
	}
}

void SetVertexNormals(McpSpatial::FMesh& Mesh, const std::atomic<bool>* Stop)
{
	auto Stopped = [Stop]() { return Stop && Stop->load(std::memory_order_relaxed); };
	TArray<FVector3d> Normals;
	Normals.Init(FVector3d::ZeroVector, Mesh.Positions.Num());
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		if (T % 65536 == 0 && Stopped()) return;
		const int32 A = Mesh.Indices[T * 3], B = Mesh.Indices[T * 3 + 1], C = Mesh.Indices[T * 3 + 2];
		// The cross product's length is twice the area: an area-weighted sum.
		const FVector3d N = (Mesh.Positions[B] - Mesh.Positions[A]) ^ (Mesh.Positions[C] - Mesh.Positions[A]);
		Normals[A] += N;
		Normals[B] += N;
		Normals[C] += N;
	}
	Mesh.NumCornerProps = 7;
	Mesh.NormalProp = 0;
	Mesh.CornerProps.SetNumUninitialized(Mesh.Indices.Num() * 7);
	for (int32 C = 0; C < Mesh.Indices.Num(); ++C)
	{
		if (C % 65536 == 0 && Stopped()) return;
		const FVector3d N = Normals[Mesh.Indices[C]].GetSafeNormal();
		double* P = &Mesh.CornerProps[C * 7];
		P[0] = N.X;
		P[1] = N.Y;
		P[2] = N.Z;
		P[3] = P[4] = P[5] = P[6] = 1.0;
	}
}

double Volume(const McpSpatial::FMesh& Mesh, const std::atomic<bool>* Stop)
{
	double V = 0.0;
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		if (T % 65536 == 0 && Stop && Stop->load(std::memory_order_relaxed)) return V;
		const FVector3d& A = Mesh.Positions[Mesh.Indices[T * 3]];
		const FVector3d& B = Mesh.Positions[Mesh.Indices[T * 3 + 1]];
		const FVector3d& C = Mesh.Positions[Mesh.Indices[T * 3 + 2]];
		V += (A | (B ^ C)) / 6.0;
	}
	return V;
}
} // namespace McpSculpt
