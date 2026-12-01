// Copyright (c) 2025 EngineWire Contributors
//
// How far each LOD of a static mesh strays from its first, for allocate_budgets' view-aware mesh loss
// (McpBudgetAllocate.h): the root mean square distance from the first LOD's vertices (an even stride of a few thousand)
// to the nearest point of the LOD's triangles of the same material, found through a uniform grid of the LOD's
// triangles. Matching the material makes it an attribute-aware distance, as a reduction's quadrics are: a metal strap
// the LOD collapsed into the leather beneath it lies a millimetre from leather but far from any metal, and that is what
// the picture shows. A view sees the distance as pixels of displacement.

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"

namespace McpBudgetAllocate
{
namespace
{
constexpr int32 MostPoints = 2048;

struct FGrid
{
	FVector3f Min = FVector3f::ZeroVector;
	float Cell = 1.f;
	FIntVector Dims = FIntVector(1);
	TMap<int32, TArray<int32>> Cells;
	TArray<FVector3f> Corners; // three per triangle
	TArray<uint32> Vertices;   // their vertex indices
	TArray<int32> Materials;   // per triangle
	TSet<int32> Present;
	float Diagonal = 0.f;

	int32 Key(int32 X, int32 Y, int32 Z) const { return (Z * Dims.Y + Y) * Dims.X + X; }
	FIntVector CellOf(const FVector3f& P) const
	{
		const FVector3f Local = (P - Min) / Cell;
		return FIntVector(FMath::Clamp(int32(Local.X), 0, Dims.X - 1), FMath::Clamp(int32(Local.Y), 0, Dims.Y - 1), FMath::Clamp(int32(Local.Z), 0, Dims.Z - 1));
	}
};

bool Build(const FStaticMeshLODResources& Lod, FGrid& Grid)
{
	const FPositionVertexBuffer& Positions = Lod.VertexBuffers.PositionVertexBuffer;
	const uint32 Indices = uint32(Lod.IndexBuffer.GetNumIndices());
	if (Positions.GetNumVertices() == 0 || Positions.GetVertexData() == nullptr || Indices < 3)
	{
		return false; // no CPU copy of the buffers
	}
	FBox3f Box(ForceInit);
	for (const FStaticMeshSection& Section : Lod.Sections)
	{
		for (uint32 Triangle = 0; Triangle < Section.NumTriangles && Section.FirstIndex + 3 * Triangle + 2 < Indices; ++Triangle)
		{
			for (uint32 Corner = 0; Corner < 3; ++Corner)
			{
				const uint32 Vertex = Lod.IndexBuffer.GetIndex(Section.FirstIndex + 3 * Triangle + Corner);
				const FVector3f P = Positions.VertexPosition(Vertex);
				Grid.Corners.Add(P);
				Grid.Vertices.Add(Vertex);
				Box += P;
			}
			Grid.Materials.Add(Section.MaterialIndex);
		}
		Grid.Present.Add(Section.MaterialIndex);
	}
	const int32 Triangles = Grid.Materials.Num();
	if (!Triangles)
	{
		return false;
	}
	const FVector3f Size = Box.GetSize() + FVector3f(1e-3f);
	Grid.Diagonal = Size.Size();
	const float Guess = FMath::Max(1e-3f, Size.GetMax() / FMath::Max(1.f, FMath::Pow(float(Triangles), 1.f / 3.f)));
	Grid.Min = Box.Min;
	Grid.Dims = FIntVector(FMath::Min(256, int32(Size.X / Guess) + 1), FMath::Min(256, int32(Size.Y / Guess) + 1), FMath::Min(256, int32(Size.Z / Guess) + 1));
	Grid.Cell = FMath::Max3(Size.X / Grid.Dims.X, Size.Y / Grid.Dims.Y, Size.Z / Grid.Dims.Z);
	for (int32 Triangle = 0; Triangle < Triangles; ++Triangle)
	{
		const FVector3f& A = Grid.Corners[3 * Triangle];
		const FVector3f& B = Grid.Corners[3 * Triangle + 1];
		const FVector3f& C = Grid.Corners[3 * Triangle + 2];
		const FIntVector Lo = Grid.CellOf(A.ComponentMin(B).ComponentMin(C)), Hi = Grid.CellOf(A.ComponentMax(B).ComponentMax(C));
		for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z)
		{
			for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
			{
				for (int32 X = Lo.X; X <= Hi.X; ++X)
				{
					Grid.Cells.FindOrAdd(Grid.Key(X, Y, Z)).Add(Triangle);
				}
			}
		}
	}
	return true;
}

// The distance from P to the nearest triangle of Material: rings of cells outward until the next ring lies farther
// than the best; the mesh's diagonal when the LOD draws nothing of that material.
double Nearest(const FGrid& Grid, const FVector3f& P, int32 Material, int32& OutTriangle, FVector& OutPoint)
{
	OutTriangle = INDEX_NONE;
	if (!Grid.Present.Contains(Material))
	{
		return Grid.Diagonal;
	}
	const FIntVector At = Grid.CellOf(P);
	double Best = DBL_MAX;
	const int32 Most = FMath::Max3(Grid.Dims.X, Grid.Dims.Y, Grid.Dims.Z);
	for (int32 Ring = 0; Ring <= Most; ++Ring)
	{
		if (Best < DBL_MAX && (Ring - 1) * Grid.Cell > Best)
		{
			break;
		}
		for (int32 Z = At.Z - Ring; Z <= At.Z + Ring; ++Z)
		{
			for (int32 Y = At.Y - Ring; Y <= At.Y + Ring; ++Y)
			{
				for (int32 X = At.X - Ring; X <= At.X + Ring; ++X)
				{
					const bool bShell = FMath::Max3(FMath::Abs(X - At.X), FMath::Abs(Y - At.Y), FMath::Abs(Z - At.Z)) == Ring;
					if (!bShell || X < 0 || Y < 0 || Z < 0 || X >= Grid.Dims.X || Y >= Grid.Dims.Y || Z >= Grid.Dims.Z)
					{
						continue;
					}
					for (const int32 Triangle : Grid.Cells.FindRef(Grid.Key(X, Y, Z)))
					{
						if (Grid.Materials[Triangle] != Material)
						{
							continue;
						}
						const FVector Q = FMath::ClosestPointOnTriangleToPoint(FVector(P), FVector(Grid.Corners[3 * Triangle]), FVector(Grid.Corners[3 * Triangle + 1]), FVector(Grid.Corners[3 * Triangle + 2]));
						const double Distance = FVector::Dist(Q, FVector(P));
						if (Distance < Best)
						{
							Best = Distance;
							OutTriangle = Triangle;
							OutPoint = Q;
						}
					}
				}
			}
		}
	}
	return Best == DBL_MAX ? Grid.Diagonal : Best;
}
} // namespace

TArray<FLodDeviation> LodDeviationsOf(const UStaticMesh& Mesh)
{
	TArray<FLodDeviation> Out;
	const FStaticMeshRenderData* Render = Mesh.GetRenderData();
	if (!Render || Render->LODResources.IsEmpty())
	{
		return Out;
	}
	// The first LOD's points: an even stride through each section's vertices, with its material.
	const FStaticMeshLODResources& First = Render->LODResources[0];
	const FPositionVertexBuffer& Positions = First.VertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& Attributes = First.VertexBuffers.StaticMeshVertexBuffer;
	TArray<uint32> Points;
	TArray<int32> Materials;
	if (Positions.GetVertexData() && Attributes.GetTangentData() && Attributes.GetTexCoordData())
	{
		const int32 Stride = FMath::Max(1, FMath::DivideAndRoundUp(int32(Positions.GetNumVertices()), MostPoints));
		for (const FStaticMeshSection& Section : First.Sections)
		{
			for (uint32 Vertex = Section.MinVertexIndex; Vertex <= Section.MaxVertexIndex && Vertex < Positions.GetNumVertices(); Vertex += Stride)
			{
				Points.Add(Vertex);
				Materials.Add(Section.MaterialIndex);
			}
		}
	}
	Out.AddDefaulted();
	for (int32 Lod = 1; Lod < Render->LODResources.Num(); ++Lod)
	{
		FLodDeviation& Deviation = Out.AddDefaulted_GetRef();
		const FStaticMeshLODResources& Coarse = Render->LODResources[Lod];
		const FStaticMeshVertexBuffer& Theirs = Coarse.VertexBuffers.StaticMeshVertexBuffer;
		FGrid Grid;
		if (Points.IsEmpty() || !Theirs.GetTangentData() || !Theirs.GetTexCoordData() || !Build(Coarse, Grid))
		{
			Deviation.Cm = -1.0; // not measurable: the caller falls back to the triangle count
			continue;
		}
		// At the nearest point, the coarse surface's interpolated normal and texture coordinate against the vertex's own.
		double Distance = 0.0, Angle = 0.0, Uv = 0.0;
		for (int32 Point = 0; Point < Points.Num(); ++Point)
		{
			const FVector3f P = Positions.VertexPosition(Points[Point]);
			int32 Triangle = INDEX_NONE;
			FVector Q;
			const double Far = Nearest(Grid, P, Materials[Point], Triangle, Q);
			Distance += FMath::Square(Far);
			if (Triangle == INDEX_NONE)
			{
				Angle += FMath::Square(UE_PI / 2.0);
				Uv += 1.0;
				continue;
			}
			const FVector Weights = FMath::ComputeBaryCentric2D(Q, FVector(Grid.Corners[3 * Triangle]), FVector(Grid.Corners[3 * Triangle + 1]), FVector(Grid.Corners[3 * Triangle + 2]));
			FVector3f Normal = FVector3f::ZeroVector;
			FVector2f Coordinate = FVector2f::ZeroVector;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const uint32 Vertex = Grid.Vertices[3 * Triangle + Corner];
				Normal += Theirs.VertexTangentZ(Vertex) * float(Weights[Corner]);
				Coordinate += Theirs.GetVertexUV(Vertex, 0) * float(Weights[Corner]);
			}
			const double Cosine = FVector3f::DotProduct(Normal.GetSafeNormal(), Attributes.VertexTangentZ(Points[Point]).GetSafeNormal());
			Angle += FMath::Square(FMath::Acos(FMath::Clamp(Cosine, -1.0, 1.0)));
			Uv += (Coordinate - Attributes.GetVertexUV(Points[Point], 0)).SizeSquared();
		}
		Deviation.Cm = FMath::Sqrt(Distance / Points.Num());
		Deviation.NormalRadians = FMath::Sqrt(Angle / Points.Num());
		Deviation.Uv = FMath::Sqrt(Uv / Points.Num());
	}
	return Out;
}
} // namespace McpBudgetAllocate
