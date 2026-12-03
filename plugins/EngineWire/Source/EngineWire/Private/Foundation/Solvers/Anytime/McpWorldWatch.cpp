// Copyright (c) 2025 EngineWire Contributors
//
// McpWorldWatch.h. A change is noted when the actor's bounds (else its location) touch the box, or the actor stood in the
// box when the watch began: so a piece moved into the box (OnActorMoved) or out of it counts, whether or not its Modify
// is broadcast (the engine broadcasts one per object per frame). The world's teardown sets Gone and waits
// for the worker's current Use to end, so a query never runs against a released physics scene.
#include "Foundation/Solvers/Anytime/McpWorldWatch.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformProcess.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectGlobals.h"

namespace McpAnytime
{
FWorldWatch::FWorldWatch(UWorld* InWorld, const FBox& InBox) : World(InWorld), Box(InBox)
{
    for (TActorIterator<AActor> It(InWorld); It; ++It)
    {
        if (Touches(*It)) Inside.Add(*It);
    }
    Modified = FCoreUObjectDelegates::OnObjectModified.AddLambda([this](UObject* Object) { Note(Object); });
    if (GEngine)
    {
        Moved = GEngine->OnActorMoved().AddLambda([this](AActor* Actor) { Note(Actor); });
        Added = GEngine->OnLevelActorAdded().AddLambda([this](AActor* Actor) { Note(Actor); });
        Deleted = GEngine->OnLevelActorDeleted().AddLambda([this](AActor* Actor) { Note(Actor); });
    }
    Cleanup = FWorldDelegates::OnWorldCleanup.AddLambda([this](UWorld* Going, bool, bool) {
        if (Going != World.Get()) return;
        bGone = true;
        while (Users.load() > 0) FPlatformProcess::YieldThread(); // the worker's Use is one short span of queries
    });
}

FWorldWatch::~FWorldWatch()
{
    FCoreUObjectDelegates::OnObjectModified.Remove(Modified);
    if (GEngine)
    {
        GEngine->OnActorMoved().Remove(Moved);
        GEngine->OnLevelActorAdded().Remove(Added);
        GEngine->OnLevelActorDeleted().Remove(Deleted);
    }
    FWorldDelegates::OnWorldCleanup.Remove(Cleanup);
}

void FWorldWatch::Note(UObject* Object)
{
    if (!Object || bChanged) return;
    const AActor* Actor = Cast<AActor>(Object);
    Note(Actor ? Actor : Object->GetTypedOuter<AActor>());
}

bool FWorldWatch::Touches(const AActor* Actor) const
{
    const FBox Bounds = Actor->GetComponentsBoundingBox(true);
    return Bounds.IsValid ? Bounds.Intersect(Box) : Box.IsInside(Actor->GetActorLocation());
}

void FWorldWatch::Note(const AActor* Actor)
{
    if (!Actor || bChanged || Actor->GetWorld() != World.Get()) return;
    bChanged = Inside.Contains(Actor) || Touches(Actor);
}

FWorldWatch::FUse::FUse(FWorldWatch& InWatch) : Watch(InWatch)
{
    Guard = new FGCScopeGuard();
    ++Watch.Users;
    bHeld = !Watch.bGone.load();
    if (!bHeld)
    {
        --Watch.Users;
        delete static_cast<FGCScopeGuard*>(Guard);
        Guard = nullptr;
    }
}

FWorldWatch::FUse::~FUse()
{
    if (!bHeld) return;
    --Watch.Users;
    delete static_cast<FGCScopeGuard*>(Guard);
}
} // namespace McpAnytime
