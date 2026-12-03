// Copyright (c) 2025 EngineWire Contributors
//
// Deferred rebuilding of the e-graph (egg's rebuild: congruence repair and analysis propagation over the worklist),
// and inspecting it: classes, classes by operator, explanations from the proof forest and a text dump.

#include "McpEGraph.h"

#include "Core/EGraph/McpEGraphDetail.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Misc/StringBuilder.h"

int32 FMcpEGraph::Rebuild()
{
	int32 Unions = 0;
	while (Pending.Num() > 0 || AnalysisPending.Num() > 0)
	{
		while (Pending.Num() > 0)
		{
			TPair<FMcpENode, FMcpEClassId> Item = Pending.Pop(MCP_DISALLOW_SHRINKING);
			// Item.Value is the parent's own node id; a node of the same canonical shape is congruent to it, and the
			// proof edge joins the two nodes, so Explain can justify it by their children.
			FMcpENode Node = Canonical(MoveTemp(Item.Key));
			if (const FMcpEClassId* Existing = Memo.Find(Node))
			{
				if (Union(*Existing, Item.Value, McpEGraphDetail::Congruence()))
				{
					++Unions;
				}
			}
			else
			{
				Memo.Add(Node, Item.Value);
			}
		}
		while (AnalysisPending.Num() > 0)
		{
			TPair<FMcpENode, FMcpEClassId> Item = AnalysisPending.Pop(MCP_DISALLOW_SHRINKING);
			const FMcpENode Node = Canonical(MoveTemp(Item.Key));
			const FMcpEClassId Class = Find(Item.Value);
			FMcpEClassData Made;
			ActiveAnalysis->Make(*this, Node, Made);
			bool bConflict = false;
			const FMcpEClassData Before = Storage[Class]->Data;
			if (ActiveAnalysis->Merge(Storage[Class]->Data, Made, bConflict))
			{
				AnalysisPending.Append(Storage[Class]->Parents);
				ActiveAnalysis->Modify(*this, Class);
			}
			if (bConflict)
			{
				NoteConflict(TEXT("analysis"), Before, Made, nullptr, &Node);
			}
		}
	}
	RebuildClasses();
	return Unions;
}

void FMcpEGraph::RebuildClasses()
{
	// Canonical, deduplicated nodes and parents in every live class; the by-operator index again.
	ByOp.Reset();
	TotalNodes = 0;
	for (TUniquePtr<FMcpEClass>& Slot : Storage)
	{
		if (!Slot.IsValid())
		{
			continue;
		}
		FMcpEClass& Class = *Slot;
		TSet<FMcpENode> Seen;
		TArray<FMcpENode> Nodes;
		for (FMcpENode& Node : Class.Nodes)
		{
			FMcpENode Canon = Canonical(MoveTemp(Node));
			if (!Seen.Contains(Canon))
			{
				Seen.Add(Canon);
				Nodes.Add(MoveTemp(Canon));
			}
		}
		Class.Nodes = MoveTemp(Nodes);
		TotalNodes += Class.Nodes.Num();
		TSet<FMcpENode> SeenParents;
		TArray<TPair<FMcpENode, FMcpEClassId>> Parents;
		for (TPair<FMcpENode, FMcpEClassId>& Item : Class.Parents)
		{
			FMcpENode Canon = Canonical(MoveTemp(Item.Key));
			if (!SeenParents.Contains(Canon))
			{
				SeenParents.Add(Canon);
				Parents.Emplace(MoveTemp(Canon), Item.Value);
			}
		}
		Class.Parents = MoveTemp(Parents);
		TSet<FName> Ops;
		for (const FMcpENode& Node : Class.Nodes)
		{
			if (!Ops.Contains(Node.Op))
			{
				Ops.Add(Node.Op);
				ByOp.FindOrAdd(Node.Op).Add(Class.Id);
			}
		}
	}
}

TArray<FMcpEClassId> FMcpEGraph::Classes() const
{
	TArray<FMcpEClassId> Out;
	Out.Reserve(LiveClasses);
	for (int32 Id = 0; Id < Storage.Num(); ++Id)
	{
		if (Storage[Id].IsValid())
		{
			Out.Add(Id);
		}
	}
	return Out;
}

const TArray<FMcpEClassId>& FMcpEGraph::ClassesWithOp(FName Op) const
{
	static const TArray<FMcpEClassId> None;
	const TArray<FMcpEClassId>* Found = ByOp.Find(Op);
	return Found ? *Found : None;
}

TArray<FName> FMcpEGraph::Explain(FMcpEClassId A, FMcpEClassId B) const
{
	TArray<FName> Out;
	TSet<TPair<FMcpEClassId, FMcpEClassId>> Seen;
	if (Proof.IsValidIndex(A) && Proof.IsValidIndex(B) && Find(A) == Find(B))
	{
		ExplainInto(A, B, Out, Seen);
	}
	return Out;
}

void FMcpEGraph::ExplainInto(FMcpEClassId A, FMcpEClassId B, TArray<FName>& Out, TSet<TPair<FMcpEClassId, FMcpEClassId>>& Seen) const
{
	if (A == B || Seen.Contains({A, B}))
	{
		return;
	}
	Seen.Add({A, B});
	// Breadth-first over the proof forest: the tree path is the unique chain of unions between the two nodes.
	TMap<FMcpEClassId, TPair<FMcpEClassId, FName>> Came;
	TArray<FMcpEClassId> Queue = {A};
	Came.Add(A, {INDEX_NONE, NAME_None});
	for (int32 Head = 0; Head < Queue.Num() && !Came.Contains(B); ++Head)
	{
		for (const FProofEdge& Edge : Proof[Queue[Head]])
		{
			if (!Came.Contains(Edge.To))
			{
				Came.Add(Edge.To, {Queue[Head], Edge.Reason});
				Queue.Add(Edge.To);
			}
		}
	}
	TArray<TPair<FMcpEClassId, FMcpEClassId>> Steps;
	TArray<FName> Reasons;
	for (FMcpEClassId At = B; At != A && Came.Contains(At);)
	{
		const TPair<FMcpEClassId, FName>& Step = Came[At];
		Steps.Insert({Step.Key, At}, 0);
		Reasons.Insert(Step.Value, 0);
		At = Step.Key;
	}
	for (int32 Index = 0; Index < Steps.Num(); ++Index)
	{
		if (Reasons[Index] != McpEGraphDetail::Congruence())
		{
			Out.Add(Reasons[Index]);
			continue;
		}
		// Two congruent nodes: equal because their children are, child by child.
		const FMcpENode& From = NodeOf[Steps[Index].Key];
		const FMcpENode& To = NodeOf[Steps[Index].Value];
		for (int32 Child = 0; Child < From.Children.Num() && Child < To.Children.Num(); ++Child)
		{
			ExplainInto(From.Children[Child], To.Children[Child], Out, Seen);
		}
	}
}

FString FMcpEGraph::Dump() const
{
	TStringBuilder<1024> Out;
	for (const FMcpEClassId Id : Classes())
	{
		const FMcpEClass& EClass = *Storage[Id];
		Out << TEXT("e") << Id << TEXT(":");
		if (EClass.Data.bConst)
		{
			Out << TEXT(" =");
			for (double Value : EClass.Data.Const)
			{
				Out << TEXT(' ') << McpEGraphDetail::NumberText(Value);
			}
		}
		for (const FMcpENode& Node : EClass.Nodes)
		{
			Out << TEXT(" [") << (Node.IsNum() ? McpEGraphDetail::NumberText(Node.Value) : Node.IsSym() ? Node.Atom.ToString() : Node.Op.ToString());
			for (FMcpEClassId Child : Node.Children)
			{
				Out << TEXT(" e") << Find(Child);
			}
			Out << TEXT(']');
		}
		Out << TEXT('\n');
	}
	return FString(Out.ToString());
}

// One analysis conflict: counted by reason, and the first few described with both classes' data.
void FMcpEGraph::NoteConflict(FName Reason, const FMcpEClassData& A, const FMcpEClassData& B, const FMcpENode* NodeA, const FMcpENode* NodeB)
{
	++ConflictCount;
	++ConflictReasons.FindOrAdd(Reason);
	if (ConflictText.Num() >= 16)
	{
		return;
	}
	auto Data = [](const FMcpEClassData& D)
	{
		TArray<FString> Values;
		for (double V : D.Const)
		{
			Values.Add(McpEGraphDetail::NumberText(V));
		}
		return FString::Printf(TEXT("{%s width %d [%s, %s]}"), D.bConst ? *FString::Join(Values, TEXT(" ")) : TEXT("?"), D.Width,
			*McpEGraphDetail::NumberText(D.Lo), *McpEGraphDetail::NumberText(D.Hi));
	};
	auto Shape = [this](const FMcpENode* Node)
	{
		if (!Node)
		{
			return FString();
		}
		TArray<FString> Children;
		for (FMcpEClassId Child : Node->Children)
		{
			Children.Add(FString::Printf(TEXT("e%d"), Find(Child)));
		}
		return FString::Printf(TEXT("(%s%s%s)"), Node->IsNum() ? *McpEGraphDetail::NumberText(Node->Value) : Node->IsSym() ? *Node->Atom.ToString() : *Node->Op.ToString(),
			Children.Num() ? TEXT(" ") : TEXT(""), *FString::Join(Children, TEXT(" ")));
	};
	ConflictText.Add(FString::Printf(TEXT("%s: %s %s with %s %s"), *Reason.ToString(), *Shape(NodeA), *Data(A), *Shape(NodeB), *Data(B)));
}
