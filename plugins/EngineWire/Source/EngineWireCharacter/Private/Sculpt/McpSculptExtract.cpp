// Copyright (c) 2025 EngineWire Contributors

#include "Sculpt/McpSculpt.h"

namespace McpSculpt
{
namespace
{
// The six Kuhn tetrahedra of a voxel: corner 0 to corner 7 by one axis at a time, in each of the six orders. A corner
// is its bits x (1), y (2), z (4). Every voxel face is split along the diagonal through its lowest corner, so
// neighbouring voxels' tetrahedra share whole faces.
constexpr int32 Tets[6][4] = {{0, 1, 3, 7}, {0, 1, 5, 7}, {0, 2, 3, 7}, {0, 2, 6, 7}, {0, 4, 5, 7}, {0, 4, 6, 7}};
} // namespace

McpSpatial::FMesh Extract(FGrid& Grid)
{
	return Extract(Grid, [](int64) { return true; });
}

McpSpatial::FMesh Extract(FGrid& Grid, TFunctionRef<bool(int64 Triangles)> Admit, const std::atomic<bool>* Stop)
{
	McpSpatial::FMesh Out;
	const FIntVector D = Grid.Dims;
	if (D.X < 2 || D.Y < 2 || D.Z < 2) return Out;
	auto Stopped = [Stop]() { return Stop && Stop->load(std::memory_order_relaxed); };
	// The border is outside, and no node is exactly on the surface: the zero set is then a closed 2-manifold.
	const float Nudge = float(1e-4 * Grid.Voxel);
	for (int32 K = 0; K < D.Z; ++K)
	{
		if (Stopped()) return Out;
		for (int32 J = 0; J < D.Y; ++J)
			for (int32 I = 0; I < D.X; ++I)
			{
				float& Phi = Grid.Phi[Grid.Index(I, J, K)];
				if (I == 0 || J == 0 || K == 0 || I == D.X - 1 || J == D.Y - 1 || K == D.Z - 1) Phi = FMath::Max(Phi, Nudge);
				else if (FMath::Abs(Phi) < Nudge) Phi = Phi < 0.0f ? -Nudge : Nudge;
			}
	}
	// The triangles the zero set has, counted before the mesh grows: one for each tetrahedron with one or three corners
	// inside, two for one with two. What holds them is asked for first (Admit), so a surface far larger than its grid's
	// faces is refused before it is built.
	int64 Triangles = 0;
	for (int32 K = 0; K + 1 < D.Z; ++K)
	{
		if (Stopped()) return Out;
		for (int32 J = 0; J + 1 < D.Y; ++J)
			for (int32 I = 0; I + 1 < D.X; ++I)
			{
				uint32 Inside = 0;
				for (int32 C = 0; C < 8; ++C) Inside |= Grid.Phi[Grid.Index(I + (C & 1), J + ((C >> 1) & 1), K + ((C >> 2) & 1))] < 0.0f ? 1u << C : 0u;
				if (Inside == 0 || Inside == 0xFF) continue;
				for (const auto& Tet : Tets)
				{
					int32 In = 0;
					for (const int32 C : Tet) In += (Inside >> C) & 1;
					Triangles += In == 2 ? 2 : (In == 1 || In == 3 ? 1 : 0);
				}
			}
	}
	if (Stopped() || !Admit(Triangles)) return Out;
	Out.Indices.Reserve(int32(FMath::Min<int64>(Triangles * 3, MAX_int32)));
	const uint64 Nodes = uint64(Grid.Phi.Num());
	TMap<uint64, int32> EdgeVertex;
	// One vertex per grid edge the surface crosses, keyed by the edge's nodes (lower first).
	auto Vertex = [&](int64 A, int64 B, const FVector3d& PA, const FVector3d& PB) -> int32
	{
		const uint64 Key = uint64(A) * Nodes + uint64(B);
		if (const int32* Found = EdgeVertex.Find(Key)) return *Found;
		const double FA = Grid.Phi[A], FB = Grid.Phi[B];
		const double T = FMath::Clamp(FA / (FA - FB), 1e-3, 1.0 - 1e-3);
		const int32 Id = Out.Positions.Add(PA + (PB - PA) * T);
		EdgeVertex.Add(Key, Id);
		return Id;
	};
	auto Emit = [&](int32 A, int32 B, int32 C, const FVector3d& Outside)
	{
		const FVector3d& PA = Out.Positions[A];
		const FVector3d N = (Out.Positions[B] - PA) ^ (Out.Positions[C] - PA);
		if ((N | (Outside - PA)) < 0.0) Swap(B, C);
		Out.Indices.Append({A, B, C});
	};
	for (int32 K = 0; K + 1 < D.Z; ++K)
	{
		if (Stopped()) return McpSpatial::FMesh();
		for (int32 J = 0; J + 1 < D.Y; ++J)
			for (int32 I = 0; I + 1 < D.X; ++I)
			{
				int64 Id[8];
				FVector3d P[8];
				int32 Negative = 0;
				for (int32 C = 0; C < 8; ++C)
				{
					const int32 X = I + (C & 1), Y = J + ((C >> 1) & 1), Z = K + ((C >> 2) & 1);
					Id[C] = Grid.Index(X, Y, Z);
					P[C] = Grid.Node(X, Y, Z);
					Negative += Grid.Phi[Id[C]] < 0.0f ? 1 : 0;
				}
				if (Negative == 0 || Negative == 8) continue;
				for (const auto& Tet : Tets)
				{
					TArray<int32, TInlineAllocator<4>> In, Outs;
					for (const int32 C : Tet) (Grid.Phi[Id[C]] < 0.0f ? In : Outs).Add(C);
					if (In.Num() == 0 || Outs.Num() == 0) continue;
					auto V = [&](int32 Ci, int32 Co) { return Id[Ci] < Id[Co] ? Vertex(Id[Ci], Id[Co], P[Ci], P[Co]) : Vertex(Id[Co], Id[Ci], P[Co], P[Ci]); };
					if (In.Num() == 1) Emit(V(In[0], Outs[0]), V(In[0], Outs[1]), V(In[0], Outs[2]), P[Outs[0]]);
					else if (In.Num() == 3) Emit(V(In[0], Outs[0]), V(In[1], Outs[0]), V(In[2], Outs[0]), P[Outs[0]]);
					else
					{
						// Two in, two out: the quad e(in0, out0), e(in0, out1), e(in1, out1), e(in1, out0).
						const int32 Q0 = V(In[0], Outs[0]), Q1 = V(In[0], Outs[1]), Q2 = V(In[1], Outs[1]), Q3 = V(In[1], Outs[0]);
						const FVector3d Outside = (P[Outs[0]] + P[Outs[1]]) * 0.5;
						Emit(Q0, Q1, Q2, Outside);
						Emit(Q0, Q2, Q3, Outside);
					}
				}
			}
	}
	return Stopped() ? McpSpatial::FMesh() : Out; // a stop during the last slab too
}
} // namespace McpSculpt
