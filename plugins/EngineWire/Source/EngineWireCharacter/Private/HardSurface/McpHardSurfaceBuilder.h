// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "HardSurface/McpHardSurface.h"

namespace McpHardSurface
{
// Builds a mesh vertex by vertex, joining vertices that land on one position (to 1e-9 cm), so the pieces of a surface
// (the six faces of a box, a cap and its wall) close into one shell.
struct FHsBuilder
{
	McpSpatial::FMesh Mesh;
	TMultiMap<FIntVector, int32> Cells; // 0.01 mm cells -> the vertices in them

	int32 Vertex(const FVector3d& P)
	{
		const FIntVector Key(FMath::FloorToInt(P.X * 1e3), FMath::FloorToInt(P.Y * 1e3), FMath::FloorToInt(P.Z * 1e3));
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				for (int32 DZ = -1; DZ <= 1; ++DZ)
				{
					TArray<int32> Found;
					Cells.MultiFind(Key + FIntVector(DX, DY, DZ), Found);
					for (int32 Index : Found)
					{
						if (FVector3d::DistSquared(Mesh.Positions[Index], P) < 1e-18) return Index;
					}
				}
			}
		}
		const int32 Index = Mesh.Positions.Add(P);
		Cells.Add(Key, Index);
		return Index;
	}

	void Tri(int32 A, int32 B, int32 C)
	{
		if (A == B || B == C || A == C) return;
		Mesh.Indices.Append({A, B, C});
	}

	// A quad A B C D, counter-clockwise from outside, split along its shorter diagonal.
	void Quad(int32 A, int32 B, int32 C, int32 D)
	{
		const TArray<FVector3d>& P = Mesh.Positions;
		if (FVector3d::DistSquared(P[A], P[C]) <= FVector3d::DistSquared(P[B], P[D]))
		{
			Tri(A, B, C);
			Tri(A, C, D);
		}
		else
		{
			Tri(A, B, D);
			Tri(B, C, D);
		}
	}

	McpSpatial::FMesh Finish()
	{
		FillCornerProps(Mesh);
		return MoveTemp(Mesh);
	}
};
} // namespace McpHardSurface
