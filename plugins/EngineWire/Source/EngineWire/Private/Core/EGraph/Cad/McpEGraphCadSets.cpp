// Copyright (c) 2025 EngineWire Contributors
//
// Reading a Union of instances as a set, for the CAD decompiler's rewrites (McpEGraphCadRules.cpp): the orders a closed
// form may fit (Szalinski's permutations: along the principal axis, row-major, by angle round the centroid) and the
// splits by structure (by mesh, into equal-step runs of an order, into rings round the centroid).

#include "Core/EGraph/Cad/McpEGraphCadDetail.h"

namespace McpEGraphCadDetail
{
namespace
{
FVector Centroid(TConstArrayView<FInstanceView> Set)
{
	FVector Sum = FVector::ZeroVector;
	for (const FInstanceView& View : Set)
	{
		Sum += View.Value.Position;
	}
	return Sum / FMath::Max(1, Set.Num());
}

// The principal axis of the positions (power iteration on the covariance), then the one across it in the ground plane
// (or, for a vertical axis, in the X-Z plane).
void Axes(TConstArrayView<FInstanceView> Set, FVector& First, FVector& Second)
{
	const FVector C = Centroid(Set);
	double M[3][3] = {{0}};
	for (const FInstanceView& View : Set)
	{
		const FVector D = View.Value.Position - C;
		for (int32 A = 0; A < 3; ++A)
		{
			for (int32 B = 0; B < 3; ++B)
			{
				M[A][B] += D[A] * D[B];
			}
		}
	}
	First = FVector(1.0, 0.37, 0.11);
	for (int32 Step = 0; Step < 64; ++Step)
	{
		const FVector Next(M[0][0] * First.X + M[0][1] * First.Y + M[0][2] * First.Z, M[1][0] * First.X + M[1][1] * First.Y + M[1][2] * First.Z,
			M[2][0] * First.X + M[2][1] * First.Y + M[2][2] * First.Z);
		if (Next.IsNearlyZero(1e-12))
		{
			First = FVector::XAxisVector;
			break;
		}
		First = Next.GetSafeNormal();
	}
	Second = FVector::CrossProduct(FMath::Abs(First.Z) < 0.9 ? FVector::ZAxisVector : FVector::YAxisVector, First).GetSafeNormal();
	if (Second.IsNearlyZero())
	{
		Second = FVector::YAxisVector;
	}
}

int32 AddPartition(FMcpEGraph& Graph, FMcpEClassId Class, const TArray<TArray<FInstanceView>>& Parts)
{
	if (Parts.Num() < 2)
	{
		return 0; // one part is the union itself
	}
	TArray<FMcpEClassId> Children;
	for (const TArray<FInstanceView>& Part : Parts)
	{
		Children.Add(UnionOf(Graph, Part));
	}
	return Join(Graph, Class, Graph.AddOp(Union, Children), TEXT("union-partition"));
}
} // namespace

FMcpEClassId UnionOf(FMcpEGraph& Graph, TConstArrayView<FInstanceView> Part)
{
	if (Part.Num() == 1)
	{
		return Part[0].Class;
	}
	TArray<FMcpEClassId> Children;
	for (const FInstanceView& View : Part)
	{
		Children.Add(View.Class);
	}
	return Graph.AddOp(Union, Children);
}

int32 Join(FMcpEGraph& Graph, FMcpEClassId Class, FMcpEClassId Made, FName Why)
{
	return Made != INDEX_NONE && Graph.Union(Class, Made, Why) ? 1 : 0;
}

TArray<TArray<FInstanceView>> Orders(TConstArrayView<FInstanceView> Set, double Tolerance)
{
	FVector First, Second;
	Axes(Set, First, Second);
	const FVector C = Centroid(Set);
	TArray<TArray<FInstanceView>> Out;
	TArray<FInstanceView> Along(Set.GetData(), Set.Num());
	Along.StableSort([&](const FInstanceView& A, const FInstanceView& B) { return (A.Value.Position | First) < (B.Value.Position | First); });
	Out.Add(Along);
	// Rows across the axis (binned by twice the tolerance), each along it.
	TArray<FInstanceView> Rows = Along;
	const double Bin = FMath::Max(Tolerance * 2.0, 1e-6);
	Rows.StableSort([&](const FInstanceView& A, const FInstanceView& B)
	{
		const double RowA = FMath::RoundToDouble((A.Value.Position | Second) / Bin), RowB = FMath::RoundToDouble((B.Value.Position | Second) / Bin);
		return RowA != RowB ? RowA < RowB : (A.Value.Position | First) < (B.Value.Position | First);
	});
	Out.Add(Rows);
	TArray<FInstanceView> Round = Along;
	Round.StableSort([&](const FInstanceView& A, const FInstanceView& B)
	{
		return FMath::Atan2(A.Value.Position.Y - C.Y, A.Value.Position.X - C.X) < FMath::Atan2(B.Value.Position.Y - C.Y, B.Value.Position.X - C.X);
	});
	Out.Add(Round);
	return Out;
}

int32 Partition(FMcpEGraph& Graph, FMcpEClassId Class, const TArray<FInstanceView>& Set, const FMcpCadOptions& Options)
{
	TMap<FName, TArray<FInstanceView>> ByMesh;
	for (const FInstanceView& View : Set)
	{
		ByMesh.FindOrAdd(View.Value.Mesh).Add(View);
	}
	if (ByMesh.Num() > 1)
	{
		TArray<TArray<FInstanceView>> Parts;
		ByMesh.GenerateValueArray(Parts);
		return AddPartition(Graph, Class, Parts);
	}
	// Equal-step runs of this order, MinRun or longer; the rest one by one.
	int32 Changed = 0;
	TArray<TArray<FInstanceView>> Parts;
	for (int32 Start = 0; Start < Set.Num();)
	{
		int32 End = Start + 1;
		if (Start + 1 < Set.Num())
		{
			const FVector Step = Set[Start + 1].Value.Position - Set[Start].Value.Position;
			End = Start + 2;
			while (End < Set.Num() && FVector::Dist(Set[End].Value.Position - Set[End - 1].Value.Position, Step) <= Options.PositionTolerance)
			{
				++End;
			}
		}
		if (End - Start < Options.MinRun)
		{
			End = Start + 1;
		}
		Parts.Add(TArray<FInstanceView>(&Set[Start], End - Start));
		Start = End;
	}
	if (Parts.ContainsByPredicate([](const TArray<FInstanceView>& Part) { return Part.Num() > 1; }))
	{
		Changed += AddPartition(Graph, Class, Parts);
	}
	// Rings: distances to the centroid clustered by the tolerance; a ring of MinRun or more, by angle.
	const FVector C = Centroid(Set);
	TArray<FInstanceView> ByRadius = Set;
	ByRadius.StableSort([&C](const FInstanceView& A, const FInstanceView& B) { return FVector::Dist(A.Value.Position, C) < FVector::Dist(B.Value.Position, C); });
	TArray<TArray<FInstanceView>> Rings;
	for (const FInstanceView& View : ByRadius)
	{
		if (Rings.Num() == 0 || FVector::Dist(View.Value.Position, C) - FVector::Dist(Rings.Last().Last().Value.Position, C) > Options.PositionTolerance)
		{
			Rings.AddDefaulted();
		}
		Rings.Last().Add(View);
	}
	TArray<TArray<FInstanceView>> RingParts;
	for (TArray<FInstanceView>& Ring : Rings)
	{
		if (Ring.Num() >= Options.MinRun)
		{
			RingParts.Add(Orders(Ring, Options.PositionTolerance)[2]);
			continue;
		}
		for (const FInstanceView& View : Ring)
		{
			RingParts.Add({View});
		}
	}
	return Changed + AddPartition(Graph, Class, RingParts);
}
} // namespace McpEGraphCadDetail
