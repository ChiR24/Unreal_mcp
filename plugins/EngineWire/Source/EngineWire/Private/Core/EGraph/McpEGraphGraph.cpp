// Copyright (c) 2025 EngineWire Contributors
//
// The hash-consed union-find e-graph (Public/McpEGraph.h): finding, adding, looking up and merging classes.
// Rebuilding and inspection live in McpEGraphRebuild.cpp.

#include "McpEGraph.h"

#include "Core/EGraph/McpEGraphDetail.h"

FMcpEGraph::FMcpEGraph(const IMcpEGraphAnalysis* InAnalysis)
	: ActiveAnalysis(InAnalysis ? InAnalysis : &McpEGraphDetail::DefaultAnalysis())
{
}

FMcpEClassId FMcpEGraph::Find(FMcpEClassId Id) const
{
	check(Parent.IsValidIndex(Id));
	FMcpEClassId Root = Id;
	while (Parent[Root] != Root)
	{
		Root = Parent[Root];
	}
	// Path compression.
	while (Parent[Id] != Root)
	{
		const FMcpEClassId Next = Parent[Id];
		Parent[Id] = Root;
		Id = Next;
	}
	return Root;
}

const FMcpEClass& FMcpEGraph::Class(FMcpEClassId Id) const
{
	const FMcpEClassId Root = Find(Id);
	check(Storage[Root].IsValid());
	return *Storage[Root];
}

FMcpEClass& FMcpEGraph::MutableClass(FMcpEClassId Id)
{
	const FMcpEClassId Root = Find(Id);
	check(Storage[Root].IsValid());
	return *Storage[Root];
}

FMcpEClassData& FMcpEGraph::MutableData(FMcpEClassId Id)
{
	return MutableClass(Id).Data;
}

void FMcpEGraph::MarkChanged(FMcpEClassId Id)
{
	for (const TPair<FMcpENode, FMcpEClassId>& Use : MutableClass(Id).Parents)
	{
		AnalysisPending.Add(Use);
	}
}

FMcpENode FMcpEGraph::Canonical(FMcpENode Node) const
{
	for (FMcpEClassId& Child : Node.Children)
	{
		Child = Find(Child);
	}
	return Node;
}

FMcpEClassId FMcpEGraph::Lookup(FMcpENode Node) const
{
	for (FMcpEClassId Child : Node.Children)
	{
		if (!Parent.IsValidIndex(Child))
		{
			return INDEX_NONE;
		}
	}
	const FMcpEClassId* Found = Memo.Find(Canonical(MoveTemp(Node)));
	return Found ? Find(*Found) : INDEX_NONE;
}

FMcpEClassId FMcpEGraph::LookupTerm(const FMcpTerm& Term) const
{
	FMcpENode Node;
	Node.Op = Term.Op;
	Node.Value = Term.Value;
	Node.Atom = Term.Atom;
	for (const FMcpTerm& Child : Term.Children)
	{
		const FMcpEClassId Found = LookupTerm(Child);
		if (Found == INDEX_NONE)
		{
			return INDEX_NONE;
		}
		Node.Children.Add(Found);
	}
	return Lookup(MoveTemp(Node));
}

FMcpEClassId FMcpEGraph::Add(FMcpENode Node)
{
	if (Node.IsNum() && Node.Value == 0.0 && !ActiveAnalysis->SignedZero())
	{
		Node.Value = 0.0; // one zero
	}
	Node = Canonical(MoveTemp(Node));
	if (const FMcpEClassId* Found = Memo.Find(Node))
	{
		return Find(*Found);
	}
	const FMcpEClassId Id = Parent.Num();
	Parent.Add(Id);
	Proof.AddDefaulted();
	NodeOf.Add(Node);
	TUniquePtr<FMcpEClass> New = MakeUnique<FMcpEClass>();
	New->Id = Id;
	New->Nodes.Add(Node);
	ActiveAnalysis->Make(*this, Node, New->Data);
	for (FMcpEClassId Child : Node.Children)
	{
		Storage[Child]->Parents.Emplace(Node, Id);
	}
	Storage.Add(MoveTemp(New));
	Memo.Add(Node, Id);
	ByOp.FindOrAdd(Node.Op).Add(Id);
	++LiveClasses;
	++TotalNodes;
	ActiveAnalysis->Modify(*this, Id);
	return Find(Id);
}

FMcpEClassId FMcpEGraph::AddInstantiation(FMcpENode Node)
{
	if (!bExplain)
	{
		return Add(MoveTemp(Node));
	}
	if (Node.IsNum() && Node.Value == 0.0 && !ActiveAnalysis->SignedZero())
	{
		Node.Value = 0.0;
	}
	if (const FMcpEClassId* Same = Exact.Find(Node))
	{
		return *Same;
	}
	if (const FMcpEClassId* Found = Memo.Find(Canonical(Node)))
	{
		// An alias id in the existing class, its proof edge a congruence the children justify.
		const FMcpEClassId Id = Parent.Num();
		const FMcpEClassId Existing = *Found;
		Parent.Add(Find(Existing));
		Proof.AddDefaulted();
		Storage.AddDefaulted();
		NodeOf.Add(Node);
		Proof[Id].Add({Existing, McpEGraphDetail::Congruence()});
		Proof[Existing].Add({Id, McpEGraphDetail::Congruence()});
		Exact.Add(MoveTemp(Node), Id);
		return Id;
	}
	const FMcpEClassId Own = Parent.Num();
	const FMcpENode Key = Node;
	Add(MoveTemp(Node));
	Exact.Add(Key, Own);
	return Own;
}

FMcpEClassId FMcpEGraph::AddTerm(const FMcpTerm& Term)
{
	FMcpENode Node;
	Node.Op = Term.Op;
	Node.Value = Term.Value;
	Node.Atom = Term.Atom;
	for (const FMcpTerm& Child : Term.Children)
	{
		Node.Children.Add(AddTerm(Child));
	}
	return Add(MoveTemp(Node));
}

FMcpEClassId FMcpEGraph::AddNum(double Value)
{
	FMcpENode Node;
	Node.Op = FMcpTerm::NumOp();
	Node.Value = Value;
	return Add(MoveTemp(Node));
}

FMcpEClassId FMcpEGraph::AddSym(FName Atom)
{
	FMcpENode Node;
	Node.Op = FMcpTerm::SymOp();
	Node.Atom = Atom;
	return Add(MoveTemp(Node));
}

FMcpEClassId FMcpEGraph::AddOp(FName Op, TConstArrayView<FMcpEClassId> Children)
{
	FMcpENode Node;
	Node.Op = Op;
	Node.Children.Append(Children.GetData(), Children.Num());
	return Add(MoveTemp(Node));
}

bool FMcpEGraph::Union(FMcpEClassId A, FMcpEClassId B, FName Reason)
{
	const FMcpEClassId OriginalA = A, OriginalB = B;
	A = Find(A);
	B = Find(B);
	if (A == B)
	{
		return false;
	}
	// The proof forest links the two ids the caller named (each is a node's first class), so a path between any two
	// ids is the chain of unions that made them equal.
	const FName Why = Reason.IsNone() ? McpEGraphDetail::Given() : Reason;
	Proof[OriginalA].Add({OriginalB, Why});
	Proof[OriginalB].Add({OriginalA, Why});

	// Union by size: the class with more nodes and parents keeps its id.
	if (Storage[A]->Nodes.Num() + Storage[A]->Parents.Num() < Storage[B]->Nodes.Num() + Storage[B]->Parents.Num())
	{
		Swap(A, B);
	}
	TUniquePtr<FMcpEClass> Absorbed = MoveTemp(Storage[B]);
	FMcpEClass& Root = *Storage[A];
	Parent[B] = A;
	--LiveClasses;

	// The absorbed class's parents may now be congruent to others: rebuild re-canonicalizes them.
	Pending.Append(Absorbed->Parents);

	bool bConflict = false;
	FMcpEClassData RootBefore = Root.Data;
	const bool bRootChanged = ActiveAnalysis->Merge(Root.Data, Absorbed->Data, bConflict);
	FMcpEClassData AbsorbedView = Absorbed->Data;
	const bool bAbsorbedChanged = ActiveAnalysis->Merge(AbsorbedView, RootBefore, bConflict);
	if (bConflict)
	{
		NoteConflict(Why, RootBefore, Absorbed->Data, Root.Nodes.Num() ? &Root.Nodes[0] : nullptr, Absorbed->Nodes.Num() ? &Absorbed->Nodes[0] : nullptr);
	}
	if (bRootChanged)
	{
		AnalysisPending.Append(Root.Parents);
	}
	if (bAbsorbedChanged)
	{
		AnalysisPending.Append(Absorbed->Parents);
	}
	for (FMcpENode& Node : Absorbed->Nodes)
	{
		ByOp.FindOrAdd(Node.Op).Add(A);
	}
	Root.Nodes.Append(MoveTemp(Absorbed->Nodes));
	Root.Parents.Append(MoveTemp(Absorbed->Parents));
	ActiveAnalysis->Modify(*this, A);
	return true;
}
