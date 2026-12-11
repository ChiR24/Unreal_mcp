// Copyright (c) 2025 EngineWire Contributors
//
// Who modified what (McpSwarm.h): every UObject::Modify of level or asset content, stamped with the caller of the request
// it ran in (user outside one), and an agent's first modification of each object kept with the values before it.

#include "Core/Swarm/McpSwarm.h"
#include "Core/Swarm/McpSwarmShelf.h"

#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/Polys.h"
#include "Engine/Selection.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Model.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpSwarm
{
namespace
{
constexpr int32 MaxTouchedPerAgent = 8192;

struct FTrack
{
	uint64 Clock = 0;
	/** The callers replaying a branch now, innermost last. */
	TArray<FString> Replaying;
	/** Per object, each modifier's latest stamp. */
	TMap<FObjectKey, TMap<FString, uint64>> Stamps;
	TMap<FString, TArray<FAgentLog>> Logs;
	FDelegateHandle Modified, Added, Deleted;
};

FTrack& Track()
{
	static FTrack State;
	return State;
}

// Level and asset content a caller can name: not a class default, an archetype, a transient object or Play's copy.
bool Followed(const UObject* Object)
{
	if (!Object || Object->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject | RF_Transient))
	{
		return false;
	}
	// A level's bookkeeping (its package, world, level, BSP model) is modified by every spawn and delete, which are
	// followed as such: as touched objects they set every agent's rollback in conflict with every other's.
	if (Object->IsA<UPackage>() || Object->IsA<UWorld>() || Object->IsA<ULevel>() || Object->IsA<UModel>() || Object->IsA<UPolys>())
	{
		return false;
	}
	const UPackage* Package = Object->GetOutermost();
	return Package != GetTransientPackage() && !Package->HasAnyPackageFlags(PKG_PlayInEditor) && !Package->GetName().StartsWith(TEXT("/Temp/"));
}

// A replay's stamp: the caller who shelved or merged, told apart from that caller's own edits.
const TCHAR* const ReplayPrefix = TEXT("swarm:");

// The caller of the request running now, else user (no request: the editor's own hand).
FString Modifier(bool& bOutAgent)
{
	if (!Track().Replaying.IsEmpty())
	{
		bOutAgent = false;
		return ReplayPrefix + Track().Replaying.Last();
	}
	const McpChangeJournal::FJournalState& Journal = McpChangeJournal::JournalState();
	FMcpCapabilityPrincipal Principal;
	bOutAgent = Journal.RequestDepth > 0 && !Journal.RequestId.IsEmpty() && McpPrequeueGate::FindRequestPrincipal(Journal.RequestId, Principal) && !Principal.Identity.IsEmpty();
	return bOutAgent ? Principal.Identity : FString(TEXT("user"));
}

void OnModified(UObject* Object)
{
	if (!Followed(Object))
	{
		return;
	}
	bool bAgent = false;
	const FString Who = Modifier(bAgent);
	FTrack& State = Track();
	const uint64 Clock = ++State.Clock;
	State.Stamps.FindOrAdd(FObjectKey(Object)).Add(Who, Clock);
	if (!bAgent)
	{
		return;
	}
	FAgentLog& Log = LogsOf(Who).Last();
	const bool bKnown = Log.Touched.ContainsByPredicate([Object](const FTouched& Each) { return Each.Object.Get() == Object; });
	if (!bKnown && Log.Touched.Num() < MaxTouchedPerAgent)
	{
		FTouched& First = Log.Touched.AddDefaulted_GetRef();
		First.Object = Object;
		First.Path = Object->GetPathName();
		First.Before = Snapshot(*Object);
		First.Clock = Clock;
	}
	const AActor* Actor = Cast<AActor>(Object) ? Cast<AActor>(Object) : Object->GetTypedOuter<AActor>();
	FString Subpath;
	const FString Node = Actor ? NodeOf(*Actor, Subpath) : FString();
	if (Actor && !Log.ParentBefore.Contains(Node))
	{
		Log.ParentBefore.Add(Node, ParentNodeOf(*Actor));
	}
}

void OnActorAdded(AActor* Actor)
{
	bool bAgent = false;
	const FString Who = Modifier(bAgent);
	if (bAgent && Followed(Actor))
	{
		LogsOf(Who).Last().Spawned.Add({Actor, ++Track().Clock});
	}
}

void OnActorDeleted(AActor* Actor)
{
	bool bAgent = false;
	const FString Who = Modifier(bAgent);
	if (!bAgent || !Followed(Actor))
	{
		return;
	}
	// An actor spawned in the same log and deleted again is neither.
	FAgentLog& Log = LogsOf(Who).Last();
	if (Log.Spawned.RemoveAll([Actor](const TPair<TWeakObjectPtr<AActor>, uint64>& Each) { return Each.Key.Get() == Actor; }) > 0)
	{
		return;
	}
	FAgentLog::FDeleted Gone;
	FString Subpath;
	Gone.Node = NodeOf(*Actor, Subpath);
	Gone.Label = Actor->GetActorLabel();
	Gone.CopyText = CopyText(*Actor);
	Gone.Clock = ++Track().Clock;
	Log.Deleted.Add(MoveTemp(Gone));
}
} // namespace

FString CopyText(AActor& Actor)
{
	// As the editor copies a selection of this one actor (its level exporter writes the map around it), so it pastes back.
	UWorld* World = Actor.GetWorld();
	if (!GEditor || !World)
	{
		return FString();
	}
	TArray<AActor*> Selected;
	GEditor->GetSelectedActors()->GetSelectedObjects<AActor>(Selected);
	GEditor->SelectNone(false, true, false);
	GEditor->SelectActor(&Actor, true, false, true);
	FString Text;
	GEditor->edactCopySelected(World, &Text);
	GEditor->SelectNone(false, true, false);
	for (AActor* Each : Selected)
	{
		GEditor->SelectActor(Each, true, false, true);
	}
	return Text;
}

TArray<AActor*> Paste(const FString& Text)
{
	TArray<AActor*> Pasted;
	if (UWorld* World = McpHandlerUtils::GetEditorWorld())
	{
		// The engine's paste makes what it pasted the selection (a failed paste leaves it as it was): another team's
		// selected actors, kept by the clear, are selected again after it.
		const TArray<AActor*> Kept = McpHandlerUtils::DeselectReachableActors();
		GEditor->edactPasteSelected(World, false, false, false, &Text);
		GEditor->GetSelectedActors()->GetSelectedObjects<AActor>(Pasted);
		Pasted.RemoveAll([&Kept](const AActor* Actor) { return Kept.Contains(Actor); });
		for (AActor* Each : Kept)
		{
			GEditor->SelectActor(Each, true, false, true);
		}
	}
	return Pasted;
}

void Start()
{
	FTrack& State = Track();
	if (!State.Modified.IsValid())
	{
		State.Modified = FCoreUObjectDelegates::OnObjectModified.AddStatic(&OnModified);
	}
	if (GEngine && !State.Added.IsValid())
	{
		State.Added = GEngine->OnLevelActorAdded().AddStatic(&OnActorAdded);
		State.Deleted = GEngine->OnLevelActorDeleted().AddStatic(&OnActorDeleted);
	}
}

void Stop()
{
	FTrack& State = Track();
	FCoreUObjectDelegates::OnObjectModified.Remove(State.Modified);
	if (GEngine)
	{
		GEngine->OnLevelActorAdded().Remove(State.Added);
		GEngine->OnLevelActorDeleted().Remove(State.Deleted);
	}
	State = FTrack();
}

TArray<FAgentLog>& LogsOf(const FString& Agent)
{
	TArray<FAgentLog>& Out = Track().Logs.FindOrAdd(Agent);
	if (Out.IsEmpty())
	{
		Out.AddDefaulted();
	}
	return Out;
}

TMap<FString, TArray<FAgentLog>>& Logs()
{
	return Track().Logs;
}

uint64 Now()
{
	return Track().Clock;
}

void Witness(uint64 Clock)
{
	Track().Clock = FMath::Max(Track().Clock, Clock);
}

FReplaying::FReplaying(const FString& Agent)
{
	Track().Replaying.Add(Agent);
}

FReplaying::~FReplaying()
{
	Track().Replaying.Pop();
}

bool LatestWrite(const UObject& Object, uint64 Clock, const FString& Except, FString& OutWho, uint64& OutClock)
{
	TArray<const UObject*> Objects{&Object};
	if (const AActor* Actor = Cast<AActor>(&Object))
	{
		TInlineComponentArray<UActorComponent*> Components(Actor);
		for (const UActorComponent* Component : Components)
		{
			Objects.Add(Component);
		}
	}
	OutClock = 0;
	for (const UObject* Each : Objects)
	{
		const TMap<FString, uint64>* Stamps = Track().Stamps.Find(FObjectKey(Each));
		for (const TPair<FString, uint64>& Stamp : Stamps ? *Stamps : TMap<FString, uint64>())
		{
			if (Stamp.Key != Except && !Stamp.Key.StartsWith(ReplayPrefix) && Stamp.Value > Clock && Stamp.Value > OutClock)
			{
				OutWho = Stamp.Key;
				OutClock = Stamp.Value;
			}
		}
	}
	return OutClock > 0;
}

FString TouchedAfter(const UObject& Object, uint64 Clock, const FString& Except)
{
	const TMap<FString, uint64>* Stamps = Track().Stamps.Find(FObjectKey(&Object));
	for (const TPair<FString, uint64>& Stamp : Stamps ? *Stamps : TMap<FString, uint64>())
	{
		// A branch Except shelved or merged is its own write; another caller's is that caller's.
		const FString Who = Stamp.Key.StartsWith(ReplayPrefix) ? Stamp.Key.RightChop(FCString::Strlen(ReplayPrefix)) : Stamp.Key;
		if (Who != Except && Stamp.Value > Clock)
		{
			return Who;
		}
	}
	return FString();
}

FString ActorTouchedAfter(const AActor& Actor, uint64 Clock, const FString& Except)
{
	FString Who = TouchedAfter(Actor, Clock, Except);
	TInlineComponentArray<UActorComponent*> Components(&Actor);
	for (int32 At = 0; Who.IsEmpty() && At < Components.Num(); ++At)
	{
		Who = Components[At] ? TouchedAfter(*Components[At], Clock, Except) : FString();
	}
	return Who;
}

} // namespace McpSwarm
