// Copyright (c) 2025 EngineWire Contributors
// Catmull-Clark refinement with semi-sharp creases.

#include "HardSurface/McpHardSurfaceBuilder.h"

namespace McpHardSurface
{
namespace
{
constexpr double InfiniteSharpness = 1e9;

TPair<int32, int32> EdgeKey(int32 A, int32 B) { return A < B ? TPair<int32, int32>(A, B) : TPair<int32, int32>(B, A); }

double Sharpness(const FCage& Cage, int32 A, int32 B)
{
	const double* S = Cage.EdgeSharpness.Find(EdgeKey(A, B));
	return S ? *S : 0.0;
}
} // namespace

bool CheckCage(const FCage& Cage, FString& OutProblem)
{
	TMap<TPair<int32, int32>, int32> Directed;
	for (int32 F = 0; F < Cage.Faces.Num(); ++F)
	{
		const TArray<int32>& Face = Cage.Faces[F];
		if (Face.Num() < 3)
		{
			OutProblem = FString::Printf(TEXT("face %d has fewer than three corners"), F);
			return false;
		}
		for (int32 I = 0; I < Face.Num(); ++I)
		{
			const int32 A = Face[I], B = Face[(I + 1) % Face.Num()];
			if (!Cage.Vertices.IsValidIndex(A))
			{
				OutProblem = FString::Printf(TEXT("face %d names vertex %d, past the %d given"), F, A, Cage.Vertices.Num());
				return false;
			}
			if (A == B)
			{
				OutProblem = FString::Printf(TEXT("face %d repeats vertex %d"), F, A);
				return false;
			}
			if (++Directed.FindOrAdd(TPair<int32, int32>(A, B)) > 1)
			{
				OutProblem = FString::Printf(TEXT("edge %d-%d runs the same way in two faces: a face is turned the wrong way, or three faces share it"), A, B);
				return false;
			}
		}
	}
	for (const TPair<TPair<int32, int32>, int32>& Edge : Directed)
	{
		if (!Directed.Contains(TPair<int32, int32>(Edge.Key.Value, Edge.Key.Key)))
		{
			OutProblem = FString::Printf(TEXT("edge %d-%d borders only one face: the cage is open there"), Edge.Key.Key, Edge.Key.Value);
			return false;
		}
	}
	return true;
}

FCage CatmullClarkStep(const FCage& Cage)
{
	struct FEdge
	{
		int32 A, B;
		int32 F0 = INDEX_NONE, F1 = INDEX_NONE;
		double S = 0.0;
	};
	const int32 NV = Cage.Vertices.Num(), NF = Cage.Faces.Num();
	TArray<FEdge> Edges;
	TMap<TPair<int32, int32>, int32> EdgeOf;
	TArray<TArray<int32>> VertexEdges, VertexFaces;
	VertexEdges.SetNum(NV);
	VertexFaces.SetNum(NV);
	TArray<FVector3d> FacePoints;
	FacePoints.SetNum(NF);
	for (int32 F = 0; F < NF; ++F)
	{
		const TArray<int32>& Face = Cage.Faces[F];
		FVector3d Sum = FVector3d::ZeroVector;
		for (int32 I = 0; I < Face.Num(); ++I)
		{
			Sum += Cage.Vertices[Face[I]];
			VertexFaces[Face[I]].Add(F);
			const TPair<int32, int32> Key = EdgeKey(Face[I], Face[(I + 1) % Face.Num()]);
			int32* Found = EdgeOf.Find(Key);
			if (!Found)
			{
				FEdge E;
				E.A = Key.Key;
				E.B = Key.Value;
				E.S = Sharpness(Cage, Key.Key, Key.Value);
				E.F0 = F;
				const int32 Index = Edges.Add(E);
				EdgeOf.Add(Key, Index);
				VertexEdges[Key.Key].Add(Index);
				VertexEdges[Key.Value].Add(Index);
			}
			else
			{
				Edges[*Found].F1 = F;
			}
		}
		FacePoints[F] = Sum / Face.Num();
	}
	auto IsSharp = [&](const FEdge& E) { return E.F1 == INDEX_NONE || E.S > 0.0; };
	auto EdgeS = [&](const FEdge& E) { return E.F1 == INDEX_NONE ? InfiniteSharpness : E.S; };

	FCage Out;
	Out.Vertices.SetNum(NV + Edges.Num() + NF);
	// Edge points.
	for (int32 I = 0; I < Edges.Num(); ++I)
	{
		const FEdge& E = Edges[I];
		const FVector3d Mid = (Cage.Vertices[E.A] + Cage.Vertices[E.B]) * 0.5;
		if (E.F1 == INDEX_NONE || E.S >= 1.0)
		{
			Out.Vertices[NV + I] = Mid;
			continue;
		}
		const FVector3d Smooth = (Cage.Vertices[E.A] + Cage.Vertices[E.B] + FacePoints[E.F0] + FacePoints[E.F1]) * 0.25;
		Out.Vertices[NV + I] = E.S > 0.0 ? FMath::Lerp(Smooth, Mid, E.S) : Smooth;
	}
	// Vertex points.
	for (int32 V = 0; V < NV; ++V)
	{
		const FVector3d& P = Cage.Vertices[V];
		const TArray<int32>& Incident = VertexEdges[V];
		const int32 N = Incident.Num();
		if (N == 0)
		{
			Out.Vertices[V] = P;
			continue;
		}
		FVector3d Q = FVector3d::ZeroVector, R = FVector3d::ZeroVector;
		for (int32 F : VertexFaces[V]) Q += FacePoints[F];
		Q /= FMath::Max(1, VertexFaces[V].Num());
		TArray<int32> SharpEdges;
		for (int32 E : Incident)
		{
			R += (Cage.Vertices[Edges[E].A] + Cage.Vertices[Edges[E].B]) * 0.5;
			if (IsSharp(Edges[E])) SharpEdges.Add(E);
		}
		R /= N;
		const FVector3d Smooth = (Q + 2.0 * R + (N - 3.0) * P) / N;
		const double* CornerS = Cage.VertexSharpness.Find(V);
		const double VS = CornerS ? *CornerS : 0.0;
		FVector3d Rule = Smooth;
		if (SharpEdges.Num() == 2)
		{
			const FEdge& E1 = Edges[SharpEdges[0]];
			const FEdge& E2 = Edges[SharpEdges[1]];
			const FVector3d O1 = Cage.Vertices[E1.A == V ? E1.B : E1.A], O2 = Cage.Vertices[E2.A == V ? E2.B : E2.A];
			const FVector3d Crease = (O1 + 6.0 * P + O2) / 8.0;
			const double Mean = 0.5 * (FMath::Min(EdgeS(E1), 1.0) + FMath::Min(EdgeS(E2), 1.0));
			Rule = Mean >= 1.0 ? Crease : FMath::Lerp(Smooth, Crease, Mean);
		}
		else if (SharpEdges.Num() > 2)
		{
			// A corner: blend from the smooth rule as the edges' mean sharpness reaches one (fully sharp: stays put).
			double Mean = 0.0;
			for (int32 E : SharpEdges) Mean += FMath::Min(EdgeS(Edges[E]), 1.0);
			Mean /= SharpEdges.Num();
			Rule = Mean >= 1.0 ? P : FMath::Lerp(Smooth, P, Mean);
		}
		if (VS > 0.0) Rule = VS >= 1.0 ? P : FMath::Lerp(Rule, P, VS);
		Out.Vertices[V] = Rule;
	}
	for (int32 F = 0; F < NF; ++F) Out.Vertices[NV + Edges.Num() + F] = FacePoints[F];
	// Faces and the children's sharpness.
	for (int32 F = 0; F < NF; ++F)
	{
		const TArray<int32>& Face = Cage.Faces[F];
		const int32 Centre = NV + Edges.Num() + F;
		for (int32 I = 0; I < Face.Num(); ++I)
		{
			const int32 Prev = Face[(I + Face.Num() - 1) % Face.Num()], Here = Face[I], Next = Face[(I + 1) % Face.Num()];
			const int32 ENext = NV + EdgeOf[EdgeKey(Here, Next)], EPrev = NV + EdgeOf[EdgeKey(Prev, Here)];
			Out.Faces.Add({Here, ENext, Centre, EPrev});
		}
	}
	for (int32 I = 0; I < Edges.Num(); ++I)
	{
		const FEdge& E = Edges[I];
		if (E.F1 == INDEX_NONE || E.S <= 0.0) continue;
		const double Child = E.S >= InfiniteSharpness * 0.5 ? E.S : FMath::Max(0.0, E.S - 1.0);
		if (Child <= 0.0) continue;
		Out.EdgeSharpness.Add(EdgeKey(E.A, NV + I), Child);
		Out.EdgeSharpness.Add(EdgeKey(NV + I, E.B), Child);
	}
	for (const TPair<int32, double>& Corner : Cage.VertexSharpness)
	{
		const double Child = Corner.Value >= InfiniteSharpness * 0.5 ? Corner.Value : FMath::Max(0.0, Corner.Value - 1.0);
		if (Child > 0.0) Out.VertexSharpness.Add(Corner.Key, Child);
	}
	return Out;
}

McpSpatial::FMesh SubdivideCage(const FCage& CageIn, int32 Levels)
{
	FCage Cage = CageIn;
	for (int32 L = 0; L < Levels; ++L) Cage = CatmullClarkStep(Cage);
	FHsBuilder Build;
	Build.Mesh.Positions = Cage.Vertices; // already one vertex per position
	for (const TArray<int32>& Face : Cage.Faces)
	{
		if (Face.Num() == 4) Build.Quad(Face[0], Face[1], Face[2], Face[3]);
		else
		{
			for (int32 I = 1; I + 1 < Face.Num(); ++I) Build.Tri(Face[0], Face[I], Face[I + 1]);
		}
	}
	return Build.Finish();
}
} // namespace McpHardSurface
