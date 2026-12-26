// Copyright (c) 2025 EngineWire Contributors
//
// verify_groom and make_groom: the mesh a groom sits on, as triangles. Roots are sampled uniformly by area, and a
// point's signed distance (in front of or behind the closest triangle) comes from a uniform grid of triangles searched
// ring by ring outward from the point's cell.

#include "Groom/McpGroom.h"

#include "Algo/BinarySearch.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"

namespace McpGroom
{
bool FSurface::Build(const FMeshDescription& Mesh, FName Slot)
{
	const FStaticMeshConstAttributes Attributes(Mesh);
	const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
	const TPolygonGroupAttributesConstRef<FName> Slots = Attributes.GetPolygonGroupMaterialSlotNames();
	TArray<FVector3f> Corners;
	TArray<int32> Order;
	for (const FTriangleID Triangle : Mesh.Triangles().GetElementIDs())
	{
		if (!Slot.IsNone() && (!Slots.IsValid() || Slots[Mesh.GetTrianglePolygonGroup(Triangle)] != Slot))
		{
			continue;
		}
		for (const FVertexID Vertex : Mesh.GetTriangleVertices(Triangle))
		{
			Order.Add(Corners.Num());
			Corners.Add(Positions[Vertex]);
		}
	}
	return Build(MoveTemp(Corners), MoveTemp(Order));
}

bool FSurface::Build(TArray<FVector3f> InPoints, TArray<int32> InIndices)
{
	Points = MoveTemp(InPoints);
	Indices.Reset(InIndices.Num());
	Grid.Reset();
	Normals.Reset();
	CumulativeArea.Reset();
	TotalArea = 0.0;
	Bounds = FBox3f(ForceInit);
	for (int32 I = 0; I + 2 < InIndices.Num(); I += 3)
	{
		const FVector3f& A = Points[InIndices[I]];
		const FVector3f& B = Points[InIndices[I + 1]];
		const FVector3f& C = Points[InIndices[I + 2]];
		// Match FStaticMeshOperations: Unreal's front normal uses the second edge first.
		const FVector3f Cross = FVector3f::CrossProduct(C - A, B - A);
		const float Squared = Cross.SizeSquared();
		if (!FMath::IsFinite(Squared) || Squared < 1.e-8f) continue; // same squared tolerance as GetSafeNormal
		const float TwiceArea = FMath::Sqrt(Squared);
		Indices.Append(InIndices.GetData() + I, 3);
		Normals.Add(Cross / TwiceArea);
		TotalArea += 0.5 * TwiceArea;
		CumulativeArea.Add(TotalArea);
		Bounds += A;
		Bounds += B;
		Bounds += C;
	}
	if (TotalArea <= 0.0)
	{
		return false;
	}
	// About two triangles a cell, at most 64 cells an axis.
	const FVector3f Size = Bounds.GetSize().ComponentMax(FVector3f(1.f));
	const double Side = FMath::Pow(Size.X * Size.Y * Size.Z * 2.0 / FMath::Max(NumTriangles(), 1), 1.0 / 3.0);
	Cells = FIntVector(FMath::Clamp(FMath::CeilToInt(Size.X / Side), 1, 64), FMath::Clamp(FMath::CeilToInt(Size.Y / Side), 1, 64), FMath::Clamp(FMath::CeilToInt(Size.Z / Side), 1, 64));
	CellSize = FVector3f(Size.X / Cells.X, Size.Y / Cells.Y, Size.Z / Cells.Z);
	Grid.SetNum(Cells.X * Cells.Y * Cells.Z);
	for (int32 Triangle = 0; Triangle < NumTriangles(); ++Triangle)
	{
		FBox3f Box(ForceInit);
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Box += Points[Indices[3 * Triangle + Corner]];
		}
		const FIntVector Low = CellOf(Box.Min), High = CellOf(Box.Max);
		for (int32 Z = Low.Z; Z <= High.Z; ++Z)
			for (int32 Y = Low.Y; Y <= High.Y; ++Y)
				for (int32 X = Low.X; X <= High.X; ++X)
				{
					Grid[CellIndex(FIntVector(X, Y, Z))].Add(Triangle);
				}
	}
	return true;
}

FIntVector FSurface::CellOf(const FVector3f& Point) const
{
	const FVector3f Local = (Point - Bounds.Min) / CellSize;
	return FIntVector(FMath::Clamp(FMath::FloorToInt(Local.X), 0, Cells.X - 1), FMath::Clamp(FMath::FloorToInt(Local.Y), 0, Cells.Y - 1),
		FMath::Clamp(FMath::FloorToInt(Local.Z), 0, Cells.Z - 1));
}

void FSurface::Sample(const FVector3f& Random, FVector3f& OutPoint, FVector3f& OutNormal) const
{
	const int32 Triangle = FMath::Min(static_cast<int32>(Algo::UpperBound(CumulativeArea, Random.X * TotalArea)), NumTriangles() - 1);
	const float Root = FMath::Sqrt(Random.Y);
	const float U = 1.f - Root, V = Root * (1.f - Random.Z), W = Root * Random.Z;
	OutPoint = Points[Indices[3 * Triangle]] * U + Points[Indices[3 * Triangle + 1]] * V + Points[Indices[3 * Triangle + 2]] * W;
	OutNormal = Normals[Triangle];
}

double FSurface::TriangleDistance(int32 Triangle, const FVector3f& Point, FVector3f& OutClosest) const
{
	OutClosest = FVector3f(FMath::ClosestPointOnTriangleToPoint(FVector(Point), FVector(Points[Indices[3 * Triangle]]), FVector(Points[Indices[3 * Triangle + 1]]),
		FVector(Points[Indices[3 * Triangle + 2]])));
	return FVector3f::Dist(Point, OutClosest);
}

double FSurface::Nearest(const FVector3f& Point, FVector3f* OutClosest, FVector3f* OutNormal) const
{
	if (Grid.IsEmpty())
	{
		return TNumericLimits<double>::Max();
	}
	// The closest triangle; among triangles as close (a shared edge or corner), the one facing the point most
	// squarely, so the sign is that of the surface around the closest point and not of one neighbour's face.
	const FIntVector Center = CellOf(Point);
	const double Step = FMath::Min3(CellSize.X, CellSize.Y, CellSize.Z);
	double Best = TNumericLimits<double>::Max(), BestFacing = -1.0;
	int32 BestTriangle = INDEX_NONE;
	FVector3f BestPoint = FVector3f::ZeroVector;
	const int32 Rings = FMath::Max3(Cells.X, Cells.Y, Cells.Z);
	for (int32 Ring = 0; Ring <= Rings; ++Ring)
	{
		for (int32 Z = FMath::Max(Center.Z - Ring, 0); Z <= FMath::Min(Center.Z + Ring, Cells.Z - 1); ++Z)
			for (int32 Y = FMath::Max(Center.Y - Ring, 0); Y <= FMath::Min(Center.Y + Ring, Cells.Y - 1); ++Y)
				for (int32 X = FMath::Max(Center.X - Ring, 0); X <= FMath::Min(Center.X + Ring, Cells.X - 1); ++X)
				{
					if (FMath::Max3(FMath::Abs(X - Center.X), FMath::Abs(Y - Center.Y), FMath::Abs(Z - Center.Z)) != Ring)
					{
						continue;
					}
					for (const int32 Triangle : Grid[CellIndex(FIntVector(X, Y, Z))])
					{
						FVector3f Closest;
						const double Distance = TriangleDistance(Triangle, Point, Closest);
						if (!FMath::IsFinite(Distance)) continue;
						const double Tie = 1e-4 * FMath::Max(1.0, Best);
						if (Distance > Best + Tie)
						{
							continue;
						}
						const double Facing = FMath::Abs(FVector3f::DotProduct((Point - Closest).GetSafeNormal(), Normals[Triangle]));
						if (Distance < Best - Tie || Facing > BestFacing)
						{
							Best = FMath::Min(Best, Distance);
							BestFacing = Facing;
							BestTriangle = Triangle;
							BestPoint = Closest;
						}
					}
				}
		// A triangle only in a further ring lies at least Ring cells from the point's cell.
		if (BestTriangle != INDEX_NONE && Best < Ring * Step)
		{
			break;
		}
	}
	if (BestTriangle == INDEX_NONE)
	{
		return TNumericLimits<double>::Max();
	}
	if (OutClosest)
	{
		*OutClosest = BestPoint;
	}
	if (OutNormal)
	{
		*OutNormal = Normals[BestTriangle];
	}
	return FVector3f::DotProduct(Point - BestPoint, Normals[BestTriangle]) < 0.f ? -Best : Best;
}
} // namespace McpGroom
