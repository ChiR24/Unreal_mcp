// Copyright (c) 2025 EngineWire Contributors
//
// system_control branch (McpSwarm.h): an agent's run of changes set aside and merged back. begin opens a branch (what
// the agent changes from then on is its own log); shelve turns the branch's changes into operations of a replicated
// scene graph (McpSwarmShelf.h: the actors it spawned and deleted, the properties it set, the attachments it changed),
// takes them off the level, and keeps them on disk, a file per actor; merge joins that graph with the level's, every
// level write since shelving entered as an operation of its own, and puts the result on the level; discard drops it.

#include "Core/Swarm/McpSwarm.h"
#include "Core/Swarm/McpSwarmShelf.h"

#include "Editor.h"
#include "Engine/Level.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "ScopedTransaction.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpSwarm
{
namespace
{
FAgentLog* FindBranch(const FString& Agent, const FString& Name)
{
	TArray<FAgentLog>& Logs = LogsOf(Agent);
	if (FAgentLog* Held = Logs.FindByPredicate([&](const FAgentLog& Log) { return Log.Branch == Name; }))
	{
		return Held;
	}
	// Shelved before the editor last started: read back from disk, ahead of the log the agent works in now.
	TSharedPtr<FShelf> Shelf = MakeShared<FShelf>();
	if (!LoadShelf(Agent, Name, *Shelf))
	{
		return nullptr;
	}
	FAgentLog& Read = Logs.InsertDefaulted_GetRef(Logs.Num() - 1);
	Read.Branch = Name;
	Read.bShelved = true;
	Read.ShelvedAt = Shelf->ShelvedAt;
	Read.Shelf = Shelf;
	return &Read;
}

// What merging Shelf would write outside the calling request's paths: the level's actors it sets or attaches again
// (another node's too, when a move of the branch's skips that node's move as a cycle), the loaded assets it sets, and
// the level the actors it spawned are pasted back into.
TArray<FString> OutsideCaller(const FShelf& Shelf)
{
	TArray<FString> Out;
	if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		return Out;
	}
	TArray<FString> Written = Shelf.Graph.Known();
	for (const FString& Node : MergeReattaches(Shelf))
	{
		Written.AddUnique(Node);
	}
	for (const FString& Node : Written)
	{
		// Found as the merge finds it: an actor of the level (one it spawned too, when an undo put it back: the merge
		// sets that one where it stands instead of pasting it), or an asset (one not loaded is not written).
		FName Property;
		const UObject* Object = Resolve(Node, FString(), Property);
		if (IsValid(Object) && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Object))
		{
			const AActor* Actor = Cast<AActor>(Object);
			Out.AddUnique(Actor ? Actor->GetActorLabel() : Object->GetPathName());
		}
	}
	const UWorld* World = McpHandlerUtils::GetEditorWorldUnheld();
	const ULevel* Into = World ? World->GetCurrentLevel() : nullptr;
	if (!Shelf.Copies.IsEmpty() && Into && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Into))
	{
		Out.Add(Into->GetOutermost()->GetName());
	}
	return Out;
}

} // namespace

AActor* PasteOne(const FString& CopyText)
{
	const TArray<AActor*> Pasted = CopyText.IsEmpty() ? TArray<AActor*>() : Paste(CopyText);
	return Pasted.Num() == 1 && IsValid(Pasted[0]) ? Pasted[0] : nullptr;
}

bool HandleBranch(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FString Agent, Op, Name;
	if (!CallerOf(Subsystem, RequestId, Socket, Agent))
	{
		return true;
	}
	Payload->TryGetStringField(TEXT("op"), Op);
	Payload->TryGetStringField(TEXT("name"), Name);
	if (Name.IsEmpty())
	{
		Subsystem.SendAutomationError(Socket, RequestId, TEXT("A branch needs a name."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	TArray<FAgentLog>& Logs = LogsOf(Agent);
	FAgentLog* Branch = FindBranch(Agent, Name);
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("branch"), Name);
	Out->SetStringField(TEXT("agent"), Agent);
    if (!Branch && ShelfExists(Agent, Name)) {
        Subsystem.SendAutomationError(Socket, RequestId, TEXT("Shelf is incomplete or unreadable. Recovery files retained; choose another branch name."), TEXT("SHELF_UNREADABLE"));
        return true;
    }
    if (Op == TEXT("begin"))
	{
		if (Branch)
		{
			Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("You have a branch %s already."), *Name), TEXT("BRANCH_EXISTS"));
			return true;
		}
		FAgentLog& Opened = Logs.AddDefaulted_GetRef();
		Opened.Branch = Name;
		Opened.Level = CurrentLevel();
		Subsystem.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Branch %s open: your changes from now on are its own, to shelve and merge later."), *Name), Out);
		return true;
	}
	if (!Branch)
	{
		Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("You have no branch %s."), *Name), TEXT("BRANCH_NOT_FOUND"));
		return true;
	}
	if (Op == TEXT("shelve"))
	{
		if (Branch->bShelved || Branch != &Logs.Last())
		{
			Subsystem.SendAutomationError(Socket, RequestId, TEXT("Only the branch you are working in now can be shelved."), TEXT("BRANCH_NOT_OPEN"));
			return true;
		}
		// Shelving writes what a rollback does (OutsideCaller): a caller held to paths shelves only a branch that writes
		// nothing outside them, and is told neither what lies outside nor how much.
		if (!OutsideCaller(*Branch).IsEmpty())
		{
			Subsystem.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("Shelving %s would write outside your allowed paths; what lies "
				"outside is neither named nor counted. Nothing was shelved."), *Name), Out, TEXT("PATH_NOT_PERMITTED"));
			return true;
		}
		// Shelving sets each object back to its value before the branch: an edit another caller or the editor's user made
		// to it since would go too, so the shelve is refused, with nothing taken off the level.
		const TArray<TSharedPtr<FJsonValue>> Since = WrittenSince(*Branch, Agent);
		if (!Since.IsEmpty())
		{
			Out->SetArrayField(TEXT("conflicts"), Since);
			Subsystem.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("%d object(s) of %s were modified by another caller or the editor's user after you (conflicts[] names them); shelving would take their edits off the level too. Nothing was shelved."),
				Since.Num(), *Name), Out, TEXT("BRANCH_CONFLICT"));
			return true;
		}
		FString Failure;
		const TSharedPtr<FShelf> Shelf = Shelve(Agent, *Branch, Failure);
		if (!Failure.IsEmpty())
		{
			if (Shelf) Logs.AddDefaulted();
			Subsystem.SendAutomationError(Socket, RequestId, Failure, Shelf ? TEXT("RESTORE_INCOMPLETE") : TEXT("SHELVE_FAILED"));
			return true;
		}
		Out->SetNumberField(TEXT("objects"), Shelf->Graph.Known().Num() - Shelf->Copies.Num());
		Out->SetNumberField(TEXT("actors"), Shelf->Copies.Num());
		Out->SetNumberField(TEXT("operations"), Shelf->Graph.Log().Num());
		const FString Message = FString::Printf(TEXT("Shelved %s: %d operation(s) over %d node(s) taken off the level and kept on disk, a file per node; merge brings them back."),
			*Name, Shelf->Graph.Log().Num(), Shelf->Graph.Known().Num());
		Logs.AddDefaulted(); // what comes next is outside the branch
		Subsystem.SendAutomationResponse(Socket, RequestId, true, Message, Out);
		return true;
	}
	if (Op == TEXT("merge") || Op == TEXT("discard"))
	{
		if (!Branch->bShelved || !Branch->Shelf.IsValid())
		{
			Subsystem.SendAutomationError(Socket, RequestId, TEXT("Shelve the branch first: an open branch's changes are on the level already."), TEXT("BRANCH_NOT_SHELVED"));
			return true;
		}
		const TSharedPtr<FShelf> Shelf = Branch->Shelf;
		const TArray<FString> Outside = Op == TEXT("merge") ? OutsideCaller(*Shelf) : TArray<FString>();
		// Only a caller held to paths gets here (OutsideCaller), and what lies outside is another team's: neither named
		// nor counted.
		if (!Outside.IsEmpty())
		{
			Subsystem.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("Merging %s would write outside your allowed paths (an object "
				"it changed, or the current level its spawned actors are pasted into); what lies outside is neither named nor counted. Nothing was merged; "
				"the branch stays shelved."), *Name), Out, TEXT("PATH_NOT_PERMITTED"));
			return true;
		}
		const auto Retire = [&]() {
			if (!DropShelf(Agent, Name)) {
				Subsystem.SendAutomationError(Socket, RequestId, TEXT("Shelf cleanup failed. Check the level before retrying."), TEXT("SHELF_RETAINED"));
				return false;
			}
			Logs.RemoveAll([&](const FAgentLog& Log) { return Log.Branch == Name; });
			return true;
		};
		if (Op == TEXT("discard"))
		{
			if (!Retire()) return true;
			Subsystem.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Discarded %s."), *Name), Out);
			return true;
		}
		if (Shelf->Level != CurrentLevel() || (Shelf->Level.IsEmpty() && !Shelf->Copies.IsEmpty())) {
			Subsystem.SendAutomationError(Socket, RequestId, TEXT("The original level is not current or could not be verified; shelf retained."), TEXT("LEVEL_CHANGED"));
			return true;
		}
		FString Prefer = TEXT("later");
		Payload->TryGetStringField(TEXT("prefer"), Prefer);
		int32 Set = 0, Conflicts = 0;
		TSharedPtr<FJsonObject> Merged = MergeShelf(*Shelf, Prefer, Set, Conflicts);
		if (!Merged) {
			Subsystem.SendAutomationError(Socket, RequestId, TEXT("Merge incomplete. The level may be partly changed; shelf retained."), TEXT("MERGE_INCOMPLETE"));
			return true;
		}
		if (!Retire()) return true;
		Merged->SetStringField(TEXT("branch"), Name);
		Merged->SetStringField(TEXT("agent"), Agent);
		Subsystem.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Merged %s: %d propert(ies) set; %d propert(ies) both wrote, each kept the %s value."), *Name, Set, Conflicts,
			Prefer == TEXT("branch") ? TEXT("branch's") : Prefer == TEXT("level") ? TEXT("level's") : TEXT("later-written")), Merged);
		return true;
	}
	Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Unknown op %s: begin, shelve, merge or discard."), *Op), TEXT("INVALID_ARGUMENT"));
	return true;
}
} // namespace McpSwarm
