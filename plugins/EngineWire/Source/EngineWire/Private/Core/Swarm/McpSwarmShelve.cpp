#include "Core/Swarm/McpSwarm.h"
#include "Core/Swarm/McpSwarmShelf.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "ScopedTransaction.h"

namespace McpSwarm
{
FString CurrentLevel()
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    return World && World->GetCurrentLevel() ? World->GetCurrentLevel()->GetOutermost()->GetName() : FString();
}
// The branch's changes as graph operations, then off the level: objects back to their values before, attachments back
// to their parents before, spawned actors copied and removed, deleted ones pasted back.
TSharedPtr<FShelf> Shelve(const FString& Agent, FAgentLog& Branch, FString& Failure)
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "ShelveBranch", "Shelve an agent's branch"));
	const FReplaying Replaying(Agent);
	TSharedPtr<FShelf> Shelf = MakeShared<FShelf>();
	Shelf->Agent = Agent;
	Shelf->Name = Branch.Branch;
	Shelf->Level = CurrentLevel();
	Failure = TEXT("The branch is incomplete or belongs to another level; kept open.");
	if (!LevelGraph().bReadable || Branch.bIncomplete || (!Branch.Level.IsEmpty() && Branch.Level != Shelf->Level)) return nullptr;
    if ((!Branch.Deleted.IsEmpty() || !Branch.Spawned.IsEmpty()) && (!World || Shelf->Level.IsEmpty())) return nullptr;
	Shelf->Graph = McpSceneCrdt::FReplica(Agent + TEXT("/") + Branch.Branch);
	Shelf->Graph.Witness(Now());
	McpSceneCrdt::FReplica& Graph = Shelf->Graph;
	const auto Existing = [&](const FString& Node) { if (!Shelf->Copies.Contains(Node)) Graph.Apply(BaseAdd(Node)); };
	for (TPair<TWeakObjectPtr<AActor>, uint64>& Spawned : Branch.Spawned)
	{
		AActor* Actor = Spawned.Key.Get();
		if (!IsValid(Actor) || !World) return nullptr;
		{
			FString Subpath;
			const FString Node = NodeOf(*Actor, Subpath);
			Graph.Add(Node);
			if (Actor->GetLevel() != World->GetCurrentLevel()) return nullptr;
			if (Shelf->Copies.Add(Node, CopyText(*Actor)).IsEmpty()) return nullptr;
			const FString Parent = ParentNodeOf(*Actor);
			if (!Parent.IsEmpty()) Graph.Move(Node, Parent);

		}
	}
	// Attachments first: a component's relative location is restored against the parent it had.
	for (const TPair<FString, FString>& Before : Branch.ParentBefore)
	{
		AActor* Actor = Shelf->Copies.Contains(Before.Key) ? nullptr : FindNode(Before.Key);
		if (IsValid(Actor) && ParentNodeOf(*Actor) != Before.Value)
		{
			Existing(Before.Key);
			Graph.Move(Before.Key, ParentNodeOf(*Actor));
			Shelf->ParentBefore.Add(Before.Key, Before.Value);

		}
	}
	for (const FTouched& Each : Branch.Touched)
	{
		UObject* Object = Each.Object.Get();
        if (!IsValid(Object)) return nullptr;
		FString Subpath;
		const FString Node = NodeOf(*Object, Subpath);
		if (Shelf->Copies.Contains(Node)) continue;
		Existing(Node);
		for (const TPair<FName, FString>& After : Snapshot(*Object))
		{
			const FString* Before = Each.Before.Find(After.Key);
			if (Before && *Before != After.Value)
			{
				const FString Key = KeyOf(Subpath, After.Key);
				Graph.Set(Node, Key, After.Value);
				Shelf->Base.FindOrAdd(Node).Add(Key, *Before);
			}
		}

	}
	for (const FAgentLog::FDeleted& Gone : Branch.Deleted)
	{
		Existing(Gone.Node);
		Graph.Remove(Gone.Node);
		if (Gone.CopyText.IsEmpty() || Gone.Level != Shelf->Level || Shelf->RemovedCopies.Contains(Gone.Node)) return nullptr;
		Shelf->RemovedCopies.Add(Gone.Node, Gone.CopyText);
	}
	Witness(Graph.Time());
	Shelf->ShelvedAt = Now();
	Failure = TEXT("Could not persist and verify the shelf; the branch is still on the level.");
	if (!SaveShelf(*Shelf)) return nullptr;
	// From here on the complete generation is recoverable, even on a partial editor refusal.
	Branch.Shelf = Shelf;
	Branch.bShelved = true;
	Branch.ShelvedAt = Shelf->ShelvedAt;
	bool bOk = true;
	for (const auto& Gone : Branch.Deleted)
	{
		AActor* Actor = PasteOne(Gone.CopyText);
		bOk &= IsValid(Actor);
		Alias(Gone.Node, Actor);
	}
	for (const auto& Before : Shelf->ParentBefore)
	{
		AActor* Actor = FindNode(Before.Key);
		if (!Actor) { bOk = false; continue; }
		AttachTo(*Actor, Before.Value);
		bOk &= ParentNodeOf(*Actor) == Before.Value;
	}
	for (const FTouched& Each : Branch.Touched)
	{
		UObject* Object = Each.Object.Get();
		FString Subpath;
		if (!Object) { bOk = false; continue; }
		if (Shelf->Copies.Contains(NodeOf(*Object, Subpath))) continue;
		Object->Modify();
		Restore(*Object, Each.Before);
		bOk &= Matches(Each.Object.Get(), Each.Before);
	}
	for (const auto& Spawned : Branch.Spawned)
	{
		if (AActor* Actor = Spawned.Key.Get()) bOk &= World->EditorDestroyActor(Actor, true);
	}
	bOk &= SaveLevelGraph();
	if (bOk)
	{
		Branch.Spawned.Reset();
		Branch.Deleted.Reset();
		Branch.Touched.Reset();
		Failure.Reset();
	}
	else Failure = TEXT("Partial level restoration. The shelf was retained for recovery; inspect the level before merging.");
	return Shelf;
}
} // namespace McpSwarm
