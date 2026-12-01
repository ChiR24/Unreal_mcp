// Copyright (c) 2025 EngineWire Contributors
//
// FGraph::Current (McpWorldGraph.h): the object layer swept once a frame while nothing an actor is made of changes. A
// placement audit asks what overlaps each of a level's actors in turn: a sweep for each would read every actor's
// transform once per actor, as walking the level did. An actor or component modified, an actor added or deleted, or a
// new frame (a moving Play world) sweeps again.

#include "Domains/Inspect/World/McpWorldGraph.h"

#include "Components/ActorComponent.h"
#include "Editor.h"
#include "GameFramework/Actor.h"
#include "Misc/CoreDelegates.h"
#include "UObject/UObjectGlobals.h"

namespace McpWorldGraph
{
namespace
{
uint64 Edits = 0;
FDelegateHandle Modified, Added, Deleted;

void Follow()
{
    if (Modified.IsValid())
    {
        return;
    }
    Modified = FCoreUObjectDelegates::OnObjectModified.AddLambda([](UObject* Object) {
        Edits += Object && (Object->IsA<AActor>() || Object->IsA<UActorComponent>()) ? 1 : 0;
    });
    if (GEngine)
    {
        Added = GEngine->OnLevelActorAdded().AddLambda([](AActor*) { ++Edits; });
        Deleted = GEngine->OnLevelActorDeleted().AddLambda([](AActor*) { ++Edits; });
    }
}
} // namespace

void FGraph::StopFollowing()
{
    FCoreUObjectDelegates::OnObjectModified.Remove(Modified);
    if (GEngine)
    {
        GEngine->OnLevelActorAdded().Remove(Added);
        GEngine->OnLevelActorDeleted().Remove(Deleted);
    }
    Modified.Reset();
    Added.Reset();
    Deleted.Reset();
    ForgetAll();
}

FGraph& FGraph::Current(UWorld* InWorld)
{
    Follow();
    FGraph& Graph = For(InWorld, false);
    if (Graph.SweptFrame != GFrameCounter || Graph.SweptEdits != Edits)
    {
        Graph.Sweep();
    }
    Graph.SweptFrame = GFrameCounter;
    Graph.SweptEdits = Edits;
    return Graph;
}
} // namespace McpWorldGraph
