// Copyright (c) 2025 EngineWire Contributors
//
// Babble's beam extraction for library learning (Public/McpEGraphBabble.h, babble section 5): which candidate
// libraries to keep is itself an extraction problem, since a library pays for its definition only across all of its
// uses. Every class keeps up to Beam pairs (the libraries its term uses, the term's cost), made from its nodes and
// its children's pairs and pruned to the Pareto front (fewer libraries or lower cost), ranked by cost with each
// library's definition shared among its expected uses. The roots' pairs are combined and ranked by the true total:
// the corpus's cost plus each used library's definition once.

#include "Core/EGraph/Babble/McpEGraphBabbleDetail.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpEGraphBabbleDetail
{
namespace
{
struct FEntry
{
	TArray<int32, TInlineAllocator<4>> Libs; // sorted, distinct
	double Cost = 0.0;

	bool operator==(const FEntry& Other) const { return Libs == Other.Libs && Cost == Other.Cost; }
};

bool Subset(const FEntry& Small, const FEntry& Large)
{
	return !Small.Libs.ContainsByPredicate([&Large](int32 Lib) { return !Large.Libs.Contains(Lib); });
}

class FBeam
{
public:
	FBeam(TConstArrayView<double> InDefs, TConstArrayView<int32> InUses, const FMcpLibOptions& InOptions)
		: Defs(InDefs), Uses(InUses), Options(InOptions)
	{
	}

	double Rank(const FEntry& Entry, bool bWhole) const
	{
		double Total = Entry.Cost;
		for (int32 Lib : Entry.Libs)
		{
			Total += bWhole ? Defs[Lib] : Defs[Lib] / FMath::Max(1, Uses[Lib]);
		}
		return Total;
	}

	// Each set of libraries once at its lowest cost; no pair another beats on both counts; the best Beam by rank, and
	// always the best with no library (the corpus as it is stays reachable).
	void Prune(TArray<FEntry>& Entries, bool bWhole) const
	{
		Entries.Sort([this, bWhole](const FEntry& A, const FEntry& B) { return Rank(A, bWhole) < Rank(B, bWhole); });
		TArray<FEntry> Kept;
		bool bPlain = false;
		for (FEntry& Entry : Entries)
		{
			const bool bBeaten = Kept.ContainsByPredicate([&Entry](const FEntry& K) { return K.Cost <= Entry.Cost && Subset(K, Entry); });
			const bool bFirstPlain = Entry.Libs.Num() == 0 && !bPlain;
			if (bBeaten || (Kept.Num() >= Options.Beam && !bFirstPlain))
			{
				continue;
			}
			bPlain |= Entry.Libs.Num() == 0;
			Kept.Add(MoveTemp(Entry));
		}
		Entries = MoveTemp(Kept);
	}

	// The pairs of Left joined with each of Right: libraries united, costs added.
	TArray<FEntry> Join(const TArray<FEntry>& Left, const TArray<FEntry>& Right, bool bWhole) const
	{
		TArray<FEntry> Out;
		for (const FEntry& A : Left)
		{
			for (const FEntry& B : Right)
			{
				FEntry Made = A;
				for (int32 Lib : B.Libs)
				{
					Made.Libs.AddUnique(Lib);
				}
				if (Made.Libs.Num() > Options.MaxLibraries)
				{
					continue;
				}
				Made.Libs.Sort();
				Made.Cost += B.Cost;
				Out.Add(MoveTemp(Made));
			}
		}
		Prune(Out, bWhole);
		return Out;
	}

private:
	TConstArrayView<double> Defs;
	TConstArrayView<int32> Uses;
	const FMcpLibOptions& Options;
};
} // namespace

TArray<int32> BeamSelect(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const TSet<FMcpEClassId>& Classes,
	const TMap<FName, int32>& LibOf, TConstArrayView<double> Defs, TConstArrayView<int32> EstimatedUses, const FMcpLibOptions& Options)
{
	const FMcpNodeCost Cost = Options.Cost ? Options.Cost : McpAstSizeCost();
	const FBeam Beam(Defs, EstimatedUses, Options);
	TArray<FMcpEClassId> Order = Classes.Array();
	Order.Sort();
	TMap<FMcpEClassId, TArray<FEntry>> Beams;
	// A fixpoint over the classes (the e-graph may be cyclic) by worklist: a class is redone when a child's pairs
	// changed, so a change travels up through its parents only.
	TArray<FMcpEClassId> Work;
	TSet<FMcpEClassId> Queued;
	for (int32 Index = Order.Num() - 1; Index >= 0; --Index)
	{
		Work.Add(Order[Index]); // popped from the end: lowest ids (leaves, mostly) first
		Queued.Add(Order[Index]);
	}
	for (int64 Steps = 0; Work.Num() > 0 && Steps < 200LL * FMath::Max(1, Order.Num()); ++Steps)
	{
		const FMcpEClassId Class = Work.Pop(MCP_DISALLOW_SHRINKING);
		Queued.Remove(Class);
		TArray<FEntry> Made;
		for (const FMcpENode& Node : Graph.Class(Class).Nodes)
		{
			const int32* Lib = LibOf.Find(Node.Op);
			const double Own = Lib ? 1.0 : Cost(Graph, Node);
			if (Own < 0.0)
			{
				continue;
			}
			FEntry Start;
			Start.Cost = Own;
			if (Lib)
			{
				Start.Libs.Add(*Lib);
			}
			TArray<FEntry> Partial = {Start};
			for (FMcpEClassId Child : Node.Children)
			{
				const TArray<FEntry>* Below = Beams.Find(Graph.Find(Child));
				Partial = Below ? Beam.Join(Partial, *Below, false) : TArray<FEntry>();
				if (Partial.Num() == 0)
				{
					break;
				}
			}
			Made.Append(MoveTemp(Partial));
		}
		Beam.Prune(Made, false);
		TArray<FEntry>& Current = Beams.FindOrAdd(Class);
		if (Made == Current)
		{
			continue;
		}
		Current = MoveTemp(Made);
		for (const TPair<FMcpENode, FMcpEClassId>& Parent : Graph.Class(Class).Parents)
		{
			const FMcpEClassId Up = Graph.Find(Parent.Value);
			if (Classes.Contains(Up) && !Queued.Contains(Up))
			{
				Queued.Add(Up);
				Work.Add(Up);
			}
		}
	}
	TArray<FEntry> Corpus = {FEntry()};
	for (FMcpEClassId Root : Roots)
	{
		const TArray<FEntry>* Below = Beams.Find(Graph.Find(Root));
		if (!Below || Below->Num() == 0)
		{
			return {};
		}
		Corpus = Beam.Join(Corpus, *Below, true);
	}
	if (Corpus.Num() == 0)
	{
		return {};
	}
	const FEntry* Best = &Corpus[0];
	for (const FEntry& Entry : Corpus)
	{
		Best = Beam.Rank(Entry, true) < Beam.Rank(*Best, true) ? &Entry : Best;
	}
	return TArray<int32>(Best->Libs.GetData(), Best->Libs.Num());
}
} // namespace McpEGraphBabbleDetail
