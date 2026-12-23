// Copyright (c) 2025 EngineWire Contributors
//
// system_control agent_changes and rollback_agent (McpSwarm.h): what each agent changed, and one agent's changes undone
// alone, newest first, each object only where no one else modified it since (else a conflict, unless force).

#include "Core/Swarm/McpSwarm.h"

#include "Editor.h"
#include "Engine/Level.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "ScopedTransaction.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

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

TArray<FString> OutsideCaller(const FAgentLog& Log)
{
	TArray<FString> Out;
	if (Log.bShelved)
	{
		return Out; // off the level already: undoing it writes nothing there
	}
	for (const TPair<TWeakObjectPtr<AActor>, uint64>& Each : Log.Spawned)
	{
		const AActor* Actor = Each.Key.Get();
		if (IsValid(Actor) && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor))
		{
			Out.AddUnique(Actor->GetActorLabel());
		}
	}
	for (const FTouched& Each : Log.Touched)
	{
		const UObject* Object = Each.Object.Get();
		if (IsValid(Object) && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Object))
		{
			Out.AddUnique(Each.Path);
		}
	}
	const UWorld* World = McpHandlerUtils::GetEditorWorldUnheld();
	const ULevel* Into = World ? World->GetCurrentLevel() : nullptr; // where Paste puts a deleted actor back
	for (const FAgentLog::FDeleted& Gone : Log.Deleted)
	{
		if (Into && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Into))
		{
			Out.AddUnique(Gone.Label);
		}
	}
	return Out;
}

TArray<TSharedPtr<FJsonValue>> WrittenSince(const FAgentLog& Log, const FString& Agent)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const TPair<TWeakObjectPtr<AActor>, uint64>& Each : Log.Spawned)
	{
		const AActor* Actor = Each.Key.Get();
		const FString By = IsValid(Actor) ? ActorTouchedAfter(*Actor, Each.Value, Agent) : FString();
		if (!By.IsEmpty())
		{
			Out.Add(MakeShared<FJsonValueObject>(Conflict(Actor->GetActorLabel(), By)));
		}
	}
	for (const FTouched& Each : Log.Touched)
	{
		const UObject* Object = Each.Object.Get();
		const FString By = IsValid(Object) ? TouchedAfter(*Object, Each.Clock, Agent) : FString();
		if (!By.IsEmpty())
		{
			Out.Add(MakeShared<FJsonValueObject>(Conflict(Each.Path, By)));
		}
	}
	return Out;
}

TSharedPtr<FJsonObject> Rollback(const FString& Agent, bool bForce, int32& OutUndone, int32& OutConflicts)
{
	OutUndone = 0;
	OutConflicts = 0;
	TArray<FAgentLog> Segments = LogsOf(Agent); // a copy: what the rollback itself modifies is stamped as it goes
	TArray<TSharedPtr<FJsonValue>> Conflicts;
	TArray<FAgentLog> Kept;
	UWorld* World = McpHandlerUtils::GetEditorWorld();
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
				const FString By = Actor ? ActorTouchedAfter(*Actor, Log.Spawned[At].Value, Agent) : FString();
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
				OutUndone += Paste(Gone.CopyText).IsEmpty() ? 0 : 1;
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
	// Another agent's work is that caller's: a caller held to paths takes back only its own, and is told nothing of others.
	const bool bHeld = McpCapabilityPrincipal::ActiveRequestIsPathRestricted();
	if (bHeld && Agent != Caller)
	{
		Subsystem.SendAutomationError(Socket, RequestId, TEXT("A caller held to paths rolls back only its own work (omit agent)."), TEXT("PATH_NOT_PERMITTED"));
		return true;
	}
	if (!Logs().Contains(Agent))
	{
		Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s changed nothing this session that is on record."), *Agent), TEXT("NOTHING_TO_ROLL_BACK"));
		return true;
	}
	// A rollback that would write outside the caller's paths is refused whole, before anything is undone.
	TArray<FString> Outside;
	for (const FAgentLog& Log : LogsOf(Agent))
	{
		for (const FString& Each : OutsideCaller(Log))
		{
			Outside.AddUnique(Each);
		}
	}
	if (!Outside.IsEmpty())
	{
		const TSharedPtr<FJsonObject> Refused = MakeShared<FJsonObject>();
		Refused->SetStringField(TEXT("agent"), Agent);
		// A held caller's are neither named nor counted: an actor's label in another team's level, and how many of that
		// team's objects the caller's edits reached (a side effect can), are that team's.
		if (!bHeld)
		{
			Refused->SetArrayField(TEXT("outside"), McpHandlerUtils::ToJsonStringArray(Outside));
			Refused->SetNumberField(TEXT("outsideCount"), Outside.Num());
		}
		const FString Message = bHeld
			? FString::Printf(TEXT("Some of the objects %s changed are outside your allowed paths, neither named nor counted. Nothing was rolled back."), *Agent)
			: FString::Printf(TEXT("%d of the objects %s changed are outside your allowed paths (outside[] names them). Nothing was rolled back."), Outside.Num(), *Agent);
		Subsystem.SendAutomationResponse(Socket, RequestId, false, Message, Refused, TEXT("PATH_NOT_PERMITTED"));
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
