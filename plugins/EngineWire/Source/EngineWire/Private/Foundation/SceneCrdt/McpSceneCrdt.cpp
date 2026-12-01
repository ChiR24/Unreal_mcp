// Copyright (c) 2025 EngineWire Contributors
//
// The replicated scene graph (McpSceneCrdt.h): the add-wins set, the tree of moves kept in stamp order with undo and
// redo, and the last-writer-wins registers, over one log.

#include "Foundation/SceneCrdt/McpSceneCrdt.h"

namespace McpSceneCrdt
{
FStamp FReplica::Next()
{
	FStamp Stamp;
	Stamp.Counter = ++Clock;
	Stamp.Replica = Id;
	return Stamp;
}

FOp FReplica::Add(const FString& Node)
{
	FOp Op;
	Op.Kind = EOp::Add;
	Op.Stamp = Next();
	Op.Node = Node;
	Apply(Op);
	return Op;
}

FOp FReplica::Remove(const FString& Node)
{
	FOp Op;
	Op.Kind = EOp::Remove;
	Op.Stamp = Next();
	Op.Node = Node;
	if (const TSet<FString>* Tags = AddTags.Find(Node))
	{
		Op.Observed = Tags->Array();
		Op.Observed.Sort();
	}
	Apply(Op);
	return Op;
}

FOp FReplica::Move(const FString& Node, const FString& Parent)
{
	FOp Op;
	Op.Kind = EOp::Move;
	Op.Stamp = Next();
	Op.Node = Node;
	Op.Parent = Parent;
	Apply(Op);
	return Op;
}

FOp FReplica::Set(const FString& Node, const FString& Key, const FString& Value)
{
	FOp Op;
	Op.Kind = EOp::Set;
	Op.Stamp = Next();
	Op.Node = Node;
	Op.Key = Key;
	Op.Value = Value;
	Apply(Op);
	return Op;
}

bool FReplica::IsAncestor(const FString& Ancestor, const FString& Node) const
{
	// The tree never holds a cycle, so the walk up ends at the root.
	for (const FString* Up = Parents.Find(Node); Up && !Up->IsEmpty(); Up = Parents.Find(*Up))
	{
		if (*Up == Ancestor)
		{
			return true;
		}
	}
	return false;
}

void FReplica::DoMove(FMoveRecord& Record)
{
	const FString* Old = Parents.Find(Record.Op.Node);
	Record.bHadParent = Old != nullptr;
	Record.OldParent = Old ? *Old : FString();
	// A node cannot go under itself or under one of its descendants: such a move is kept in the log and does nothing.
	if (Record.Op.Node == Record.Op.Parent || IsAncestor(Record.Op.Node, Record.Op.Parent))
	{
		return;
	}
	Parents.Add(Record.Op.Node, Record.Op.Parent);
}

void FReplica::UndoMove(const FMoveRecord& Record)
{
	if (Record.bHadParent)
	{
		Parents.Add(Record.Op.Node, Record.OldParent);
	}
	else
	{
		Parents.Remove(Record.Op.Node);
	}
}

bool FReplica::Apply(const FOp& Op)
{
	bool bHad = false;
	Seen.Add(Op.Stamp.Key(), &bHad);
	if (bHad)
	{
		return false;
	}
	Clock = FMath::Max(Clock, Op.Stamp.Counter);
	Ops.Add(Op);
	switch (Op.Kind)
	{
	case EOp::Add:
		AddTags.FindOrAdd(Op.Node).Add(Op.Stamp.Key());
		break;
	case EOp::Remove:
		RemovedTags.FindOrAdd(Op.Node).Append(Op.Observed);
		break;
	case EOp::Set:
	{
		TPair<FStamp, FString>* Held = Registers.FindOrAdd(Op.Node).Find(Op.Key);
		if (!Held || Held->Key < Op.Stamp)
		{
			Registers.FindOrAdd(Op.Node).Add(Op.Key, {Op.Stamp, Op.Value});
		}
		break;
	}
	case EOp::Move:
	{
		// Undo the moves stamped after this one, newest first; apply it; redo them in order, each judged again.
		int32 At = Moves.Num();
		while (At > 0 && Op.Stamp < Moves[At - 1].Op.Stamp)
		{
			UndoMove(Moves[--At]);
		}
		FMoveRecord Record;
		Record.Op = Op;
		DoMove(Record);
		Moves.Insert(MoveTemp(Record), At);
		for (int32 Redo = At + 1; Redo < Moves.Num(); ++Redo)
		{
			DoMove(Moves[Redo]);
		}
		break;
	}
	}
	return true;
}

int32 FReplica::Merge(const FReplica& Other)
{
	int32 Applied = 0;
	for (const FOp& Op : Other.Ops)
	{
		Applied += Apply(Op) ? 1 : 0;
	}
	return Applied;
}

bool FReplica::Alive(const FString& Node) const
{
	const TSet<FString>* Tags = AddTags.Find(Node);
	const TSet<FString>* Gone = RemovedTags.Find(Node);
	for (const FString& Tag : Tags ? *Tags : TSet<FString>())
	{
		if (!Gone || !Gone->Contains(Tag))
		{
			return true;
		}
	}
	return false;
}

TArray<FString> FReplica::Known() const
{
	TSet<FString> All;
	for (const FOp& Op : Ops)
	{
		All.Add(Op.Node);
	}
	TArray<FString> Out = All.Array();
	Out.Sort();
	return Out;
}

TArray<FString> FReplica::Nodes() const
{
	TArray<FString> Out = Known().FilterByPredicate([this](const FString& Node) { return Alive(Node); });
	return Out;
}

FString FReplica::ParentOf(const FString& Node) const
{
	const FString* Parent = Parents.Find(Node);
	return Parent ? *Parent : FString();
}

const FString* FReplica::ValueOf(const FString& Node, const FString& Key) const
{
	const TMap<FString, TPair<FStamp, FString>>* Of = Registers.Find(Node);
	const TPair<FStamp, FString>* Held = Of ? Of->Find(Key) : nullptr;
	return Held ? &Held->Value : nullptr;
}

TMap<FString, FString> FReplica::Properties(const FString& Node) const
{
	TMap<FString, FString> Out;
	if (const TMap<FString, TPair<FStamp, FString>>* Of = Registers.Find(Node))
	{
		for (const auto& Pair : *Of)
		{
			Out.Add(Pair.Key, Pair.Value.Value);
		}
	}
	Out.KeySort([](const FString& A, const FString& B) { return A < B; });
	return Out;
}

FString FReplica::Digest() const
{
	FString Out;
	for (const FString& Node : Known())
	{
		Out += FString::Printf(TEXT("%s%s<%s"), Alive(Node) ? TEXT("+") : TEXT("-"), *Node, *ParentOf(Node));
		for (const TPair<FString, FString>& Each : Properties(Node))
		{
			Out += FString::Printf(TEXT(" %s=%s"), *Each.Key, *Each.Value);
		}
		Out += TEXT("\n");
	}
	return Out;
}
} // namespace McpSceneCrdt
