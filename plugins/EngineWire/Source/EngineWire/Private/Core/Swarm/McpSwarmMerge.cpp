// Copyright (c) 2025 EngineWire Contributors
//
// Merging a shelved branch (McpSwarmShelf.h). What the level holds now for each node the branch touched is compared
// with what the level's graph knows (or, for a key it never merged, the value before the branch): a difference is a
// write some caller made since, entered into the level's graph as an operation stamped when that caller wrote it, and
// an actor someone modified since is added again. The branch's graph is then merged in (later write wins per property,
// the add-wins set, the move log), and the level is set to the merged state for those nodes. Branches merged in any
// order leave the level the same.

#include "Core/Swarm/McpSwarm.h"
#include "Core/Swarm/McpSwarmShelf.h"

#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ScopedTransaction.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpSwarm
{
namespace
{
// An operation for a write the level's graph did not see: stamped when the writer wrote it (now, when unknown), and
// told apart from every other by its writer, node and key.
McpSceneCrdt::FOp Seen(McpSceneCrdt::EOp Kind, const UObject* Object, const FShelf& Shelf, const FString& Node, const FString& Key, FString& OutWho)
{
	uint64 Clock = 0;
	if (!Object || !LatestWrite(*Object, Shelf.ShelvedAt, Shelf.Agent, OutWho, Clock))
	{
		OutWho = TEXT("user");
		Clock = Now();
	}
	McpSceneCrdt::FOp Op;
	Op.Kind = Kind;
	Op.Stamp.Counter = Clock;
	Op.Stamp.Replica = OutWho + TEXT("#") + Node + TEXT("#") + Key;
	Op.Node = Node;
	Op.Key = Key;
	return Op;
}

// The merge worked out on a copy of the level's graph, the level and the stored graph left as they are.
struct FPlan
{
	McpSceneCrdt::FReplica Graph;
	/** Nodes whose parent the merge sets: the branch's moves, and other nodes' moves a branch move makes a cycle of
	 *  (skipped now), or no longer does. */
	TArray<FString> Reparent;
	/** Properties the branch and a level write since both set. */
	struct FBoth { FString Node, Key, Level, Who; };
	TArray<FBoth> Both;
};

FPlan Plan(const FShelf& Shelf)
{
	FPlan Out;
	Out.Graph = LevelGraph().Graph;
	McpSceneCrdt::FReplica& Graph = Out.Graph;
	Graph.Witness(Now());
	TSet<FString> Moved;
	for (const McpSceneCrdt::FOp& Op : Shelf.Graph.Log())
	{
		if (Op.Kind == McpSceneCrdt::EOp::Move) Moved.Add(Op.Node);
	}
	TArray<FPlan::FBoth>& Both = Out.Both;
	const TArray<FString> Nodes = Shelf.Graph.Known();
	for (const FString& Node : Nodes)
	{
		if (!Shelf.Copies.Contains(Node)) Graph.Apply(BaseAdd(Node));
		AActor* Actor = FindNode(Node);
		bool bWritten = false;
		for (const TPair<FString, FString>& Branch : Shelf.Graph.Properties(Node))
		{
			FName Property;
			UObject* Object = Resolve(Node, Branch.Key, Property);
			const FValues Now = Object ? Snapshot(*Object) : FValues();
			const FString* Current = Now.Find(Property);
			const FString* Known = Graph.ValueOf(Node, Branch.Key);
			const TMap<FString, FString>* Base = Shelf.Base.Find(Node);
			Known = Known ? Known : Base ? Base->Find(Branch.Key) : nullptr;
			if (Current && Known && *Current != *Known)
			{
				FString Who;
				McpSceneCrdt::FOp Op = Seen(McpSceneCrdt::EOp::Set, Object, Shelf, Node, Branch.Key, Who);
				Op.Value = *Current;
				Graph.Apply(Op);
				if (*Current != Branch.Value) Both.Add({Node, Branch.Key, *Current, Who});
				bWritten = true;
			}
		}
		if (Actor && Moved.Contains(Node))
		{
			const FString Current = ParentNodeOf(*Actor);
			const FString* Before = Shelf.ParentBefore.Find(Node);
			const bool bKnown = Graph.Log().ContainsByPredicate([&](const McpSceneCrdt::FOp& Op) { return Op.Kind == McpSceneCrdt::EOp::Move && Op.Node == Node; });
			if (Current != (bKnown ? Graph.ParentOf(Node) : Before ? *Before : FString()))
			{
				FString Who;
				McpSceneCrdt::FOp Op = Seen(McpSceneCrdt::EOp::Move, Actor, Shelf, Node, TEXT("@parent"), Who);
				Op.Parent = Current;
				Graph.Apply(Op);
				bWritten = true;
			}
		}
		// An actor modified since by anyone is added again: an edit wins over the branch's delete of it.
		FString Who;
		uint64 Clock = 0;
		if (Actor && (bWritten || LatestWrite(*Actor, Shelf.ShelvedAt, Shelf.Agent, Who, Clock)))
		{
			Graph.Apply(Seen(McpSceneCrdt::EOp::Add, Actor, Shelf, Node, TEXT("@add"), Who));
		}
	}
	// Each node's parent before the merge: a move of the branch can undo or redo moves of other nodes (one skipped
	// as a cycle now, or no longer), whose actors are attached again too.
	TMap<FString, FString> ParentWas;
	for (const FString& Node : Graph.Known())
	{
		ParentWas.Add(Node, Graph.ParentOf(Node));
	}
	Graph.Merge(Shelf.Graph);
	Out.Reparent = Moved.Array();
	for (const TPair<FString, FString>& Was : ParentWas)
	{
		if (Graph.ParentOf(Was.Key) != Was.Value) Out.Reparent.AddUnique(Was.Key);
	}
	return Out;
}
} // namespace

TArray<FString> MergeReattaches(const FShelf& Shelf)
{
	return Plan(Shelf).Reparent;
}

TSharedPtr<FJsonObject> MergeShelf(const FShelf& Shelf, const FString& Prefer, int32& OutSet, int32& OutConflicts)
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!LevelGraph().bReadable || !Shelf.bReadable) return nullptr;
	// A path-restricted principal can merge its own assets without being given the open level.
	if (!World && Shelf.Graph.Log().ContainsByPredicate([](const McpSceneCrdt::FOp& Op) {
		return !Op.Node.StartsWith(TEXT("object:")) || Op.Kind == McpSceneCrdt::EOp::Move;
	})) return nullptr;
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "MergeBranch", "Merge an agent's branch"));
	const FReplaying Replaying(Shelf.Agent);
	FPlan Merged = Plan(Shelf);
	McpSceneCrdt::FReplica& Graph = Merged.Graph;
	const TArray<FString>& Reparent = Merged.Reparent;
	const TArray<FString> Nodes = Shelf.Graph.Known();
	// A preference over the later write is a write of its own, later than both.
	TArray<TSharedPtr<FJsonValue>> Conflicts;
	for (const FPlan::FBoth& Each : Merged.Both)
	{
		const FString Branch = Shelf.Graph.ValueOf(Each.Node, Each.Key) ? *Shelf.Graph.ValueOf(Each.Node, Each.Key) : FString();
		if (Prefer == TEXT("branch") || Prefer == TEXT("level"))
		{
			Graph.Set(Each.Node, Each.Key, Prefer == TEXT("branch") ? Branch : Each.Level);
		}
		const FString* Kept = Graph.ValueOf(Each.Node, Each.Key);
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("node"), Each.Node);
		Row->SetStringField(TEXT("property"), Each.Key);
		Row->SetStringField(TEXT("branch"), Branch.Left(200));
		Row->SetStringField(TEXT("level"), Each.Level.Left(200));
		Row->SetStringField(TEXT("kept"), Kept && *Kept == Branch ? TEXT("branch") : TEXT("level"));
		Row->SetStringField(TEXT("writtenSinceBy"), Each.Who);
		Conflicts.Add(MakeShared<FJsonValueObject>(Row));
	}
	// The level set to the merged state: existence first, then attachment (detaching before attaching, so no step
	// holds a cycle), then properties, a component's relative ones against the parent it now has.
	bool bComplete = true;
	int32 Made = 0, Removed = 0;
	OutSet = 0;
	for (const FString& Node : Nodes)
	{
		AActor* Actor = FindNode(Node);
		if (Node.StartsWith(TEXT("actor:")) && Graph.Alive(Node) && !Actor && Shelf.Copies.Contains(Node))
		{
			Actor = PasteOne(Shelf.Copies[Node]);
			Alias(Node, Actor);
			Made += Actor ? 1 : 0;
			bComplete &= IsValid(Actor);
		}
		if (Node.StartsWith(TEXT("actor:")) && Graph.Alive(Node) && !Actor) bComplete = false;
		if (!Actor && !Graph.Alive(Node) && Shelf.RemovedCopies.Contains(Node)) bComplete = false;
		if (Node.StartsWith(TEXT("actor:")) && !Graph.Alive(Node) && Actor && World)
		{
			if (World->EditorDestroyActor(Actor, true)) ++Removed;
			else bComplete = false;
		}
	}
	for (const bool bAttach : {false, true})
	{
		for (const FString& Node : Reparent)
		{
			AActor* Actor = Graph.Alive(Node) ? FindNode(Node) : nullptr;
			const FString Parent = Graph.ParentOf(Node);
			if (Graph.Alive(Node) && (!Actor || (!Parent.IsEmpty() && !FindNode(Parent)))) { bComplete = false; continue; }
			if (Actor && (bAttach ? !Parent.IsEmpty() : ParentNodeOf(*Actor) != Parent))
			{
				AttachTo(*Actor, bAttach ? Parent : FString());
				bComplete &= ParentNodeOf(*Actor) == (bAttach ? Parent : FString());
			}
		}
	}
	for (const FString& Node : Nodes)
	{
		if (Node.StartsWith(TEXT("actor:")) && !Graph.Alive(Node))
		{
			continue;
		}
		for (const TPair<FString, FString>& Branch : Shelf.Graph.Properties(Node))
		{
			FName Property;
			UObject* Object = Resolve(Node, Branch.Key, Property);
			const FString* Value = Graph.ValueOf(Node, Branch.Key);
			if (Object && Value)
			{
				Object->Modify();
				const FValues Wanted{{Property, *Value}};
				OutSet += Restore(*Object, Wanted);
				bComplete &= Matches(Resolve(Node, Branch.Key, Property), Wanted);
			}
			else bComplete = false;
		}
	}
	Witness(Graph.Time());
	if (!bComplete) return nullptr;
	Swap(LevelGraph().Graph, Graph);
	if (!SaveLevelGraph()) { Swap(LevelGraph().Graph, Graph); return nullptr; }
	OutConflicts = Conflicts.Num();
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("propertiesSet"), OutSet);
	Out->SetNumberField(TEXT("actorsRestored"), Made);
	Out->SetNumberField(TEXT("actorsRemoved"), Removed);
	Out->SetNumberField(TEXT("operations"), Shelf.Graph.Log().Num());
	Out->SetArrayField(TEXT("conflicts"), Conflicts);
	return Out;
}
} // namespace McpSwarm
