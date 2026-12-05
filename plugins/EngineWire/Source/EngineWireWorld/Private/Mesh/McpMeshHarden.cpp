// Copyright (c) 2025 EngineWire Contributors
//
// Harden (McpMeshHarden.h): degenerate faces, winding that disagrees with neighbours across shared edges and unwelded
// seams, seams left open, and closed pieces wound inside out. Pure on a dynamic mesh, so tests build meshes by hand.

#include "Mesh/McpMeshHarden.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "DynamicMeshEditor.h"
#include "Util/IndexUtil.h"

namespace McpMeshHarden
{
namespace
{
struct FLink
{
	int32 Other = 0;
	uint8 Flip = 0;  // 1 when the two faces run their shared edge the same way: they disagree
};

void RemoveDegenerates(UE::Geometry::FDynamicMesh3& Mesh, FStats& Stats)
{
	TArray<int32> Gone;
	for (const int32 Triangle : Mesh.TriangleIndicesItr())
	{
		const UE::Geometry::FIndex3i Corners = Mesh.GetTriangle(Triangle);
		const FVector3d A = Mesh.GetVertex(Corners.A), B = Mesh.GetVertex(Corners.B), C = Mesh.GetVertex(Corners.C);
		if (((B - A).Cross(C - A)).Length() < 1e-6)  // as check_mesh counts a degenerate face
		{
			Gone.Add(Triangle);
		}
	}
	for (const int32 Triangle : Gone)
	{
		Stats.DegenerateRemoved += Mesh.RemoveTriangle(Triangle, true, false) == UE::Geometry::EMeshResult::Ok ? 1 : 0;
	}
}

// The place each corner of an open edge is at: corners closer than WeldCm are one place, found through a grid of
// WeldCm cells and each cell's neighbours (rounding to the grid alone split two near corners either side of a cell
// line), joined as welding joins them.
TMap<int32, int32> Places(const UE::Geometry::FDynamicMesh3& Mesh, double WeldCm)
{
	TMap<int32, int32> Parent;
	const auto Find = [&Parent](int32 Vertex)
	{
		while (Parent[Vertex] != Vertex)
		{
			Parent[Vertex] = Parent[Parent[Vertex]];
			Vertex = Parent[Vertex];
		}
		return Vertex;
	};
	TMap<FIntVector, TArray<int32>> Grid;
	for (const int32 Edge : Mesh.BoundaryEdgeIndicesItr())
	{
		const UE::Geometry::FIndex2i Ends = Mesh.GetEdgeV(Edge);
		for (const int32 Vertex : {Ends.A, Ends.B})
		{
			if (Parent.Contains(Vertex))
			{
				continue;
			}
			Parent.Add(Vertex, Vertex);
			const FVector3d At = Mesh.GetVertex(Vertex);
			const FIntVector Cell(FMath::FloorToInt32(At.X / WeldCm), FMath::FloorToInt32(At.Y / WeldCm), FMath::FloorToInt32(At.Z / WeldCm));
			for (int32 Step = 0; Step < 27; ++Step)
			{
				for (const int32 Near : Grid.FindRef(Cell + FIntVector(Step % 3 - 1, (Step / 3) % 3 - 1, Step / 9 - 1)))
				{
					if (FVector3d::DistSquared(At, Mesh.GetVertex(Near)) < WeldCm * WeldCm)
					{
						Parent[Find(Near)] = Find(Vertex);
					}
				}
			}
			Grid.FindOrAdd(Cell).Add(Vertex);
		}
	}
	TMap<int32, int32> Out;
	for (const TPair<int32, int32>& Each : Parent)
	{
		Out.Add(Each.Key, Find(Each.Key));
	}
	return Out;
}

// Faces joined by an edge both use, and faces whose open edges lie at the same places (an unwelded seam: welding would
// join them were they wound alike).
TMap<int32, TArray<FLink>> Links(const UE::Geometry::FDynamicMesh3& Mesh, double WeldCm)
{
	using namespace UE::Geometry;
	TMap<int32, TArray<FLink>> Out;
	const auto Add = [&Out](int32 A, int32 B, uint8 Flip)
	{
		Out.FindOrAdd(A).Add({B, Flip});
		Out.FindOrAdd(B).Add({A, Flip});
	};
	const TMap<int32, int32> Place = Places(Mesh, WeldCm);
	TMap<TPair<int32, int32>, TArray<TPair<int32, bool>>> Open;  // the edge's places, low first: its face and whether it runs low to high
	for (const int32 Edge : Mesh.EdgeIndicesItr())
	{
		const FIndex2i Faces = Mesh.GetEdgeT(Edge);
		if (Faces.B != FDynamicMesh3::InvalidID)
		{
			const FIndex2i Ends = Mesh.GetEdgeV(Edge);
			const bool bAForward = IndexUtil::FindTriOrderedEdge(Ends.A, Ends.B, Mesh.GetTriangle(Faces.A)) != IndexConstants::InvalidID;
			const bool bBForward = IndexUtil::FindTriOrderedEdge(Ends.A, Ends.B, Mesh.GetTriangle(Faces.B)) != IndexConstants::InvalidID;
			Add(Faces.A, Faces.B, bAForward == bBForward ? 1 : 0);
			continue;
		}
		const FIndex2i Ends = Mesh.GetOrientedBoundaryEdgeV(Edge);
		const int32 From = Place.FindRef(Ends.A), To = Place.FindRef(Ends.B);
		if (From == To)
		{
			continue;
		}
		const bool bLowFirst = From < To;
		Open.FindOrAdd(bLowFirst ? MakeTuple(From, To) : MakeTuple(To, From)).Add({Faces.A, bLowFirst});
	}
	for (const TPair<TPair<int32, int32>, TArray<TPair<int32, bool>>>& Each : Open)
	{
		// Only a pair is a seam; three or more open edges at one place are a fan the faces cannot all agree round.
		if (Each.Value.Num() == 2 && Each.Value[0].Key != Each.Value[1].Key)
		{
			Add(Each.Value[0].Key, Each.Value[1].Key, Each.Value[0].Value == Each.Value[1].Value ? 1 : 0);
		}
	}
	return Out;
}

// Each joined piece: which faces disagree with the first, then the side with less area is turned.
void Orient(UE::Geometry::FDynamicMesh3& Mesh, double WeldCm, FStats& Stats)
{
	const TMap<int32, TArray<FLink>> Joins = Links(Mesh, WeldCm);
	TMap<int32, uint8> Side;
	TArray<int32> Turn;
	for (const int32 Start : Mesh.TriangleIndicesItr())
	{
		if (Side.Contains(Start))
		{
			continue;
		}
		TArray<int32> Piece = {Start};
		Side.Add(Start, 0);
		double Area[2] = {0.0, 0.0};
		for (int32 Next = 0; Next < Piece.Num(); ++Next)
		{
			const int32 Face = Piece[Next];
			Area[Side[Face]] += Mesh.GetTriArea(Face);
			for (const FLink& Link : Joins.FindRef(Face))
			{
				const uint8 Want = Side[Face] ^ Link.Flip;
				if (const uint8* Seen = Side.Find(Link.Other))
				{
					Stats.Conflicts += *Seen != Want ? 1 : 0;
					continue;
				}
				Side.Add(Link.Other, Want);
				Piece.Add(Link.Other);
			}
		}
		const uint8 Minority = Area[1] > Area[0] ? 0 : 1;
		for (const int32 Face : Piece)
		{
			if (Side[Face] == Minority)
			{
				Turn.Add(Face);
			}
		}
	}
	Stats.Conflicts /= 2;  // each disagreeing join is met from both of its faces
	if (!Turn.IsEmpty())
	{
		UE::Geometry::FDynamicMeshEditor(&Mesh).ReverseTriangleOrientations(Turn, true);
		Stats.TrianglesTurned += Turn.Num();
	}
}

void Weld(UE::Geometry::FDynamicMesh3& Mesh, double WeldCm, FStats& Stats)
{
	UE::Geometry::FMergeCoincidentMeshEdges Merge(&Mesh);
	Merge.MergeVertexTolerance = WeldCm;
	Merge.MergeSearchTolerance = 2.0 * WeldCm;
	Merge.OnlyUniquePairs = true;
	// Open edges counted here (the merger reports its own counts only on newer engines): each weld joins two into one.
	const auto OpenEdges = [&Mesh]()
	{
		int32 Open = 0;
		for (const int32 Edge : Mesh.EdgeIndicesItr())
		{
			Open += Mesh.IsBoundaryEdge(Edge) ? 1 : 0;
		}
		return Open;
	};
	const int32 OpenBefore = OpenEdges();
	Merge.Apply();
	Stats.SeamEdgesWelded += FMath::Max(0, (OpenBefore - OpenEdges()) / 2);
}

// Closed pieces (every edge shared by two faces) that enclose a negative volume, as check_mesh measures it, turned round.
void TurnInsideOut(UE::Geometry::FDynamicMesh3& Mesh, FStats& Stats)
{
	using namespace UE::Geometry;
	TSet<int32> Seen;
	for (const int32 Start : Mesh.TriangleIndicesItr())
	{
		if (Seen.Contains(Start))
		{
			continue;
		}
		TArray<int32> Piece = {Start};
		Seen.Add(Start);
		bool bClosed = true;
		double Volume = 0.0;
		FAxisAlignedBox3d Box = FAxisAlignedBox3d::Empty();
		for (int32 Next = 0; Next < Piece.Num(); ++Next)
		{
			const FIndex3i Corners = Mesh.GetTriangle(Piece[Next]);
			const FVector3d A = Mesh.GetVertex(Corners.A), B = Mesh.GetVertex(Corners.B), C = Mesh.GetVertex(Corners.C);
			Volume += A.Dot(C.Cross(B)) / 6.0;
			Box.Contain(A);
			const FIndex3i Near = Mesh.GetTriNeighbourTris(Piece[Next]);
			for (int32 Side = 0; Side < 3; ++Side)
			{
				bClosed &= Near[Side] != FDynamicMesh3::InvalidID;
				if (Near[Side] != FDynamicMesh3::InvalidID && !Seen.Contains(Near[Side]))
				{
					Seen.Add(Near[Side]);
					Piece.Add(Near[Side]);
				}
			}
		}
		const double Size = Box.MaxDim();
		if (bClosed && Volume < -1e-9 * Size * Size * Size)
		{
			FDynamicMeshEditor(&Mesh).ReverseTriangleOrientations(Piece, true);
			++Stats.PiecesTurned;
		}
	}
}
} // namespace

FStats Harden(UE::Geometry::FDynamicMesh3& Mesh, const FOptions& Options)
{
	FStats Stats;
	const double WeldCm = FMath::Max(Options.WeldCm, 1e-4);
	RemoveDegenerates(Mesh, Stats);
	if (Options.bOrient)
	{
		Orient(Mesh, WeldCm, Stats);
	}
	Weld(Mesh, WeldCm, Stats);
	if (Options.bTurnInsideOut)
	{
		TurnInsideOut(Mesh, Stats);
	}
	if (Options.bRecomputeNormals && Mesh.HasAttributes() && Mesh.Attributes()->PrimaryNormals())
	{
		UE::Geometry::FMeshNormals::InitializeOverlayTopologyFromOpeningAngle(&Mesh, Mesh.Attributes()->PrimaryNormals(), Options.HardEdgeDegrees);
		UE::Geometry::FMeshNormals::QuickRecomputeOverlayNormals(Mesh);
	}
	return Stats;
}
} // namespace McpMeshHarden
