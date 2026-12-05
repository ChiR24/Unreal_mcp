// Copyright (c) 2025 EngineWire Contributors
//
// system_control agent_changes and rollback_agent (McpSwarm.h): what each agent changed, and one agent's changes undone
// alone, newest first, each object only where no one else modified it since (else a conflict, unless force).

#include "Core/Swarm/McpSwarm.h"

#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "GameFramework/Actor.h"
#include "ScopedTransaction.h"

namespace McpSwarm
{
namespace
{
TSharedPtr<FJsonObject> Conflict(const FString& What, const FString& By)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("object"), What);
	Out->SetStringField(TEXT("modifiedSinceBy"), By);
	return Out;
}

TSharedPtr<FJsonObject> Summary(const FString& Agent, const TArray<FAgentLog>& Logs)
{
	int32 Touched = 0, Spawned = 0, Deleted = 0;
	TArray<TSharedPtr<FJsonValue>> Branches, Objects;
	for (const FAgentLog& Log : Logs)
	{
		Touched += Log.Touched.Num();
		Spawned += Log.Spawned.Num();
		Deleted += Log.Deleted.Num();
		if (!Log.Branch.IsEmpty())
		{
			Branches.Add(MakeShared<FJsonValueString>(Log.Branch + (Log.bShelved ? TEXT(" (shelved)") : TEXT(" (open)"))));
		}
		for (int32 At = 0; At < Log.Touched.Num() && Objects.Num() < 25; ++At)
		{
			Objects.Add(MakeShared<FJsonValueString>(Log.Touched[At].Path));
		}
	}
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("agent"), Agent);
	Out->SetNumberField(TEXT("objectsModified"), Touched);
	Out->SetNumberField(TEXT("actorsSpawned"), Spawned);
	Out->SetNumberField(TEXT("actorsDeleted"), Deleted);
	Out->SetArrayField(TEXT("branches"), Branches);
	Out->SetArrayField(TEXT("objects"), Objects);
	return Out;
}
} // namespace

TSharedPtr<FJsonObject> Rollback(const FString& Agent, bool bForce, int32& OutUndone, int32& OutConflicts)
{
	OutUndone = 0;
	OutConflicts = 0;
	TArray<FAgentLog> Segments = LogsOf(Agent); // a copy: what the rollback itself modifies is stamped as it goes
	TArray<TSharedPtr<FJsonValue>> Conflicts;
	TArray<FAgentLog> Kept;
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "RollbackAgent", "Roll back an agent's changes"));
		for (int32 L = Segments.Num() - 1; L >= 0; --L)
		{
			FAgentLog& Log = Segments[L];
			if (Log.bShelved)
			{
				Kept.Insert(Log, 0); // already off the level: discard the branch to drop it
				continue;
			}
			FAgentLog Left;
			Left.Branch = Log.Branch;
			for (int32 At = Log.Spawned.Num() - 1; At >= 0; --At)
			{
				AActor* Actor = Log.Spawned[At].Key.Get();
				const FString By = Actor ? TouchedAfter(*Actor, Log.Spawned[At].Value, Agent) : FString();
				if (!IsValid(Actor) || !World)
				{
					continue;
				}
				if (!By.IsEmpty() && !bForce)
				{
					Conflicts.Add(MakeShared<FJsonValueObject>(Conflict(Actor->GetActorLabel(), By)));
					Left.Spawned.Add(Log.Spawned[At]);
					continue;
				}
				World->EditorDestroyActor(Actor, true);
				++OutUndone;
			}
			for (int32 At = Log.Touched.Num() - 1; At >= 0; --At)
			{
				UObject* Object = Log.Touched[At].Object.Get();
				AActor* Owner = Object ? (Object->IsA<AActor>() ? Cast<AActor>(Object) : Object->GetTypedOuter<AActor>()) : nullptr;
				if (!IsValid(Object) || Log.Spawned.ContainsByPredicate([Owner](const TPair<TWeakObjectPtr<AActor>, uint64>& Each) { return Owner && Each.Key.Get() == Owner; }))
				{
					continue; // gone with an actor rolled back above, deleted since, or the agent's own spawn (its spawn decides)
				}
				const FString By = TouchedAfter(*Object, Log.Touched[At].Clock, Agent);
				if (!By.IsEmpty() && !bForce)
				{
					Conflicts.Add(MakeShared<FJsonValueObject>(Conflict(Log.Touched[At].Path, By)));
					Left.Touched.Add(Log.Touched[At]);
					continue;
				}
				Object->Modify();
				OutUndone += Restore(*Object, Log.Touched[At].Before) > 0 ? 1 : 0;
			}
			for (const FAgentLog::FDeleted& Gone : Log.Deleted)
			{
				OutUndone += Paste(Gone.CopyText) > 0 ? 1 : 0;
			}
			if (!Left.Touched.IsEmpty() || !Left.Spawned.IsEmpty())
			{
				Kept.Insert(Left, 0);
			}
		}
	}
	OutConflicts = Conflicts.Num();
	// What was undone is forgotten; what conflicted stays, for a forced rollback later.
	Kept.Add(FAgentLog());
	Logs().Add(Agent, Kept);
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("undone"), OutUndone);
	Out->SetArrayField(TEXT("conflicts"), Conflicts);
	return Out;
}

bool HandleAgents(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const TPair<FString, TArray<FAgentLog>>& Each : Logs())
	{
		Rows.Add(MakeShared<FJsonValueObject>(Summary(Each.Key, Each.Value)));
	}
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetArrayField(TEXT("agents"), Rows);
	Subsystem.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d agent(s) changed content this session."), Rows.Num()), Out);
	return true;
}

bool HandleRollback(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FString Caller, Agent;
	if (!CallerOf(Subsystem, RequestId, Socket, Caller))
	{
		return true;
	}
	Agent = Payload->HasField(TEXT("agent")) ? Payload->GetStringField(TEXT("agent")) : Caller;
	if (!Logs().Contains(Agent))
	{
		Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s changed nothing this session that is on record."), *Agent), TEXT("NOTHING_TO_ROLL_BACK"));
		return true;
	}
	bool bForce = false;
	Payload->TryGetBoolField(TEXT("force"), bForce);
	int32 Undone = 0, Conflicts = 0;
	TSharedPtr<FJsonObject> Out = Rollback(Agent, bForce, Undone, Conflicts);
	// The rollback's own modifications are the caller's: forget them, or a second rollback would undo the first.
	if (Caller == Agent)
	{
		TArray<FAgentLog>& Mine = LogsOf(Agent);
		Mine.Last() = FAgentLog();
	}
	Out->SetStringField(TEXT("agent"), Agent);
	Subsystem.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Undid %d change(s) of %s as one undo step; %d object(s) another caller modified since were left%s."),
		Undone, *Agent, Conflicts, Conflicts > 0 && !bForce ? TEXT(" (force rolls them back too)") : TEXT("")), Out);
	return true;
}
} // namespace McpSwarm
