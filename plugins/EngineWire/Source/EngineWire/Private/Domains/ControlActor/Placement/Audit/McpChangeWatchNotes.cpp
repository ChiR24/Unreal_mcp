// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/Audit/McpChangeWatchNotes.h"

#include "Core/Security/McpPrequeueGate.h"
#include "Domains/ControlActor/Placement/Audit/McpAuditFinding.h"
#include "Domains/ControlActor/Placement/Audit/McpChangeWatch.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "GameFramework/Actor.h"
#include "UObject/UObjectGlobals.h"

namespace
{
using McpChangeWatch::FWatchBefore;
using McpChangeWatch::FWatchNotes;

FString GWatchRequestId;
FWatchNotes GWatch;
TMap<FString, FWatchNotes> GWatchKept; // by the request whose next bracket goes on from them
FDelegateHandle GWatchModifiedHandle;
FDelegateHandle GWatchAddedHandle;
FDelegateHandle GWatchOpenedHandle;

// Editor-level actors only: a play world is thrown away when play stops, and its game spawns its own actors. A
// Blueprint compile respawns every placed instance (GIsReinstancing) and a child actor is respawned with its parent's
// construction script; neither moved anything, and the editor's own actor-added listeners skip them alike.
void WatchNote(AActor* Actor, bool bNew)
{
    const UWorld* World = Actor ? Actor->GetWorld() : nullptr;
    if (!World || World->WorldType != EWorldType::Editor || GIsReinstancing || Actor->IsTemplate() ||
        Actor->HasAnyFlags(RF_Transient) || Actor->IsChildActor() || Actor->bIsEditorPreviewActor)
    {
        return;
    }
    if (FWatchBefore* Known = GWatch.Touched.Find(Actor))
    {
        Known->bNew |= bNew; // a component modified while the actor spawned noted it first
        return;
    }
    FWatchBefore& Before = GWatch.Touched.Add(Actor);
    Before.bNew = bNew;
    Before.Path = Actor->GetPathName();
    McpContentAudit::Fingerprint(Actor, Before.Where, Before.Drawn, &Before.Stood); // Modify is called before the change, so this is the old state
}

// The Blueprint an edit of Object changes: the asset, a component template, a construction-script node or its defaults.
const UBlueprint* WatchBlueprintOf(const UObject* Object)
{
    if (const UBlueprint* Blueprint = Cast<UBlueprint>(Object))
    {
        return Blueprint;
    }
    if (const USCS_Node* Node = Cast<USCS_Node>(Object))
    {
        return Node->GetSCS() ? Node->GetSCS()->GetBlueprint() : nullptr;
    }
    const UClass* Class = Object->HasAnyFlags(RF_ClassDefaultObject) ? Object->GetClass() : Cast<UClass>(Object->GetOuter());
    return Class ? UBlueprint::GetBlueprintFromClass(Class) : nullptr;
}

void WatchBlueprintCopies(const UObject* Object)
{
    const UBlueprint* Blueprint = GIsReinstancing ? nullptr : WatchBlueprintOf(Object);
    UClass* Class = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!Class || !World || !Class->IsChildOf(AActor::StaticClass()))
    {
        return;
    }
    for (TActorIterator<AActor> It(World, Class); It; ++It)
    {
        const FString Path = It->GetPathName();
        if (!GWatch.Copies.Contains(Path))
        {
            FWatchBefore& Before = GWatch.Copies.Add(Path);
            McpContentAudit::Fingerprint(*It, Before.Where, Before.Drawn, &Before.Stood);
        }
    }
}

void WatchOnModified(UObject* Object)
{
    if (!IsInGameThread() || !Object)
    {
        return;
    }
    const UActorComponent* Component = Cast<UActorComponent>(Object);
    if (AActor* Actor = Cast<AActor>(Object))
    {
        WatchNote(Actor, false);
    }
    else if (Component && Component->GetOwner())
    {
        WatchNote(Component->GetOwner(), false);
    }
    else
    {
        WatchBlueprintCopies(Object);
    }
}

void WatchOnAdded(AActor* Actor)
{
    if (IsInGameThread())
    {
        WatchNote(Actor, true);
    }
}

// The open notes go to those kept for RequestId: what an actor was before is what the first touch noted.
void WatchKeep(const FString& RequestId)
{
    FWatchNotes& Kept = GWatchKept.FindOrAdd(RequestId);
    for (const TPair<TWeakObjectPtr<AActor>, FWatchBefore>& Pair : GWatch.Touched)
    {
        FWatchBefore* const Known = Kept.Touched.Find(Pair.Key);
        if (Known) { Known->bNew |= Pair.Value.bNew; }
        else { Kept.Touched.Add(Pair.Key, Pair.Value); }
    }
    for (const TPair<FString, FWatchBefore>& Pair : GWatch.Copies)
    {
        if (!Kept.Copies.Contains(Pair.Key)) { Kept.Copies.Add(Pair.Key, Pair.Value); }
    }
    for (TPair<TObjectKey<AActor>, uint32>& Told : GWatch.Reported)
    {
        if (AActor* const Actor = Told.Value == 0 ? Told.Key.ResolveObjectPtr() : nullptr)
        {
            uint32 Drawn = 0;
            McpPlacement::McpRefreshBounds(Actor);
            McpContentAudit::Fingerprint(Actor, Told.Value, Drawn);
        }
    }
    Kept.Reported.Append(GWatch.Reported);
    GWatch = FWatchNotes();
}
} // namespace

namespace McpChangeWatch
{
void Begin(const FString& RequestId)
{
    End();
    GWatchRequestId = RequestId;
    GWatchKept.RemoveAndCopyValue(RequestId, GWatch);
    // The engine reports a Modify once per object per frame, so an actor an earlier request in the same frame touched
    // went unseen by this one. The set only spares listeners a repeat notice within a frame; clearing it costs one.
    FCoreUObjectDelegates::ObjectsModifiedThisFrame.Empty();
    GWatchModifiedHandle = FCoreUObjectDelegates::OnObjectModified.AddStatic(&WatchOnModified);
    // Opening a level makes its Blueprint actors anew and fixes others up: the call placed none of them, and 64 of a level of
    // instanced walls took two minutes to compare with those around them. The event comes last in LoadMap.
    GWatchOpenedHandle = FEditorDelegates::OnMapOpened.AddLambda([](const FString&, bool) { GWatch = FWatchNotes(); GWatchKept.Reset(); });
    if (GEngine)
    {
        GWatchAddedHandle = GEngine->OnLevelActorAdded().AddStatic(&WatchOnAdded);
    }
}

// A reply sent after its handler returned carries these checks only when its work runs inside
// UEngineWireSubsystem::RunLatentReply (settle_physics); call_editor_tool and long tasks do not edit placement.
void End()
{
    FCoreUObjectDelegates::OnObjectModified.Remove(GWatchModifiedHandle);
    if (GEngine)
    {
        GEngine->OnLevelActorAdded().Remove(GWatchAddedHandle);
    }
    FEditorDelegates::OnMapOpened.Remove(GWatchOpenedHandle);
    GWatchModifiedHandle.Reset();
    GWatchAddedHandle.Reset();
    GWatchOpenedHandle.Reset();
    GWatch = FWatchNotes();
    GWatchRequestId.Reset();
}

void NotePlacementReported(const AActor* Actor)
{
    if (!GWatchRequestId.IsEmpty() && Actor)
    {
        GWatch.Reported.Add(Actor, 0);
    }
}

const FWatchNotes* NotesOf(const FString& RequestId)
{
    return !GWatchRequestId.IsEmpty() && RequestId == GWatchRequestId ? &GWatch : nullptr;
}

void Keep(const FString& RequestId)
{
    if (!RequestId.IsEmpty() && RequestId == GWatchRequestId)
    {
        WatchKeep(RequestId);
    }
}

bool KeepForScript(const FString& StepId)
{
    const FString Script = StepId.Left(StepId.Find(TEXT("#step"), ESearchCase::CaseSensitive, ESearchDir::FromEnd));
    if (StepId != GWatchRequestId || !McpPrequeueGate::IsStepRequest(StepId, Script))
    {
        return false;
    }
    WatchKeep(Script);
    return true;
}

void Forget(const FString& RequestId)
{
    GWatchKept.Remove(RequestId);
}
} // namespace McpChangeWatch
