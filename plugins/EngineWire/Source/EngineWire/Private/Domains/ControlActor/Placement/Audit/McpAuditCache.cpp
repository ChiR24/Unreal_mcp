// Copyright (c) 2025 EngineWire Contributors
//
// audit_placement's incremental cache (McpAuditCache.h). Every call still reads every actor's fingerprint, which is
// cheap; what it saves is the checks themselves, which test each actor against every other one.

#include "Domains/ControlActor/Placement/Audit/McpAuditCache.h"
#include "Domains/ControlActor/Placement/Audit/McpAuditCacheState.h"

#include "Components/PrimitiveComponent.h"
#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/ControlActor/Placement/McpPlacementTilt.h"
#include "Editor.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Misc/CoreDelegates.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace McpAuditCache
{
namespace
{
constexpr double FallReach = 100000.0; // the ground trace and the fall sweep: a kilometre down
constexpr int32 MaxChangedBeforeFull = 4096;

void DropAll(const FString& Why)
{
    if (State().DropWhy.IsEmpty())
    {
        State().DropWhy = Why;
    }
}

// What a modified object means for the cache: its actor's results, or, for an asset, everyone's.
void Touched(UObject* Object)
{
    FState& S = State();
    if (!Object || S.bComputing || !S.World.IsValid())
    {
        return;
    }
    AActor* Actor = Cast<AActor>(Object);
    Actor = Actor ? Actor : Object->GetTypedOuter<AActor>();
    if (Actor)
    {
        if (Actor->GetWorld() == S.World.Get())
        {
            S.Dirty.Add(Actor);
        }
        return;
    }
    // A level or a world is modified whenever an actor joins it; the actor itself is then new, which the scan sees.
    if (Object->IsA<ULevel>() || Object->IsA<UWorld>() || Object->GetTypedOuter<ULevel>() || Object->GetOutermost() == GetTransientPackage())
    {
        return;
    }
    DropAll(FString::Printf(TEXT("%s changed, which any actor's checks can read"), *Object->GetPathName()));
}

void Hook()
{
    FState& S = State();
    if (S.Hooks.Num() > 0)
    {
        return;
    }
    S.Hooks.Add(FCoreUObjectDelegates::OnObjectModified.AddStatic(&Touched));
    S.Hooks.Add(FCoreUObjectDelegates::OnObjectPropertyChanged.AddStatic([](UObject* Object, FPropertyChangedEvent&) { Touched(Object); }));
    S.Hooks.Add(FEditorDelegates::PostUndoRedo.AddStatic([]() { DropAll(TEXT("undo or redo")); }));
    S.Hooks.Add(FEditorDelegates::MapChange.AddStatic([](uint32) { DropAll(TEXT("the map changed")); }));
    S.Hooks.Add(FWorldDelegates::LevelAddedToWorld.AddStatic([](ULevel*, UWorld*) { DropAll(TEXT("a level was added")); }));
    S.Hooks.Add(FWorldDelegates::LevelRemovedFromWorld.AddStatic([](ULevel*, UWorld*) { DropAll(TEXT("a level was removed")); }));
    FCoreDelegates::OnPreExit.AddStatic([]()
    {
        FState& Exiting = State();
        if (Exiting.Hooks.Num() == 6)
        {
            FCoreUObjectDelegates::OnObjectModified.Remove(Exiting.Hooks[0]);
            FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(Exiting.Hooks[1]);
            FEditorDelegates::PostUndoRedo.Remove(Exiting.Hooks[2]);
            FEditorDelegates::MapChange.Remove(Exiting.Hooks[3]);
            FWorldDelegates::LevelAddedToWorld.Remove(Exiting.Hooks[4]);
            FWorldDelegates::LevelRemovedFromWorld.Remove(Exiting.Hooks[5]);
        }
        Exiting.Hooks.Reset();
        Exiting.Cache.Reset();
    });
}

bool SameSnap(const FSnap& A, const FSnap& B)
{
    return A.Where == B.Where && A.Drawn == B.Drawn && A.Body == B.Body && A.Box.IsValid == B.Box.IsValid && (!A.Box.IsValid || A.Box.Equals(B.Box, 0.01));
}
} // namespace

FSnap SnapOf(const AActor* Actor)
{
    FSnap Snap;
    McpContentAudit::Fingerprint(Actor, Snap.Where, Snap.Drawn);
    Snap.Body = HashCombine(GetTypeHash(Actor->IsHidden()), PointerHash(Actor->GetAttachParentActor()));
    for (const FName& Tag : Actor->Tags)
    {
        Snap.Body = HashCombine(Snap.Body, GetTypeHash(Tag));
    }
    TInlineComponentArray<UPrimitiveComponent*> Parts(Actor);
    for (const UPrimitiveComponent* Part : Parts)
    {
        // Bounds from the part's transform, not its cached Bounds, which a part moved without an update still holds.
        Snap.Box += Part->CalcBounds(Part->GetComponentTransform()).GetBox();
        const uint32 Body = HashCombine(GetTypeHash(uint8(Part->GetCollisionEnabled())), GetTypeHash(uint8(Part->GetCollisionObjectType())));
        Snap.Body = HashCombine(Snap.Body, HashCombine(Body, GetTypeHash(Part->BodyInstance.bSimulatePhysics)));
    }
    return Snap;
}

double TouchMargin(const FBox& Bounds)
{
    // McpBoxSample and McpSlabSample allow a graze of at most 12% of the smallest half-extent, never under 4.
    return Bounds.IsValid ? 5.0 + 0.12 * Bounds.GetExtent().GetMax() : 5.0;
}

FBox ReadRegion(const FBox& Bounds, double Margin)
{
    if (!Bounds.IsValid)
    {
        return FBox(ForceInit);
    }
    return FBox(Bounds.Min - FVector(Margin, Margin, Margin + FallReach), Bounds.Max + FVector(Margin));
}

FSession::FSession(UWorld* World, bool bFull)
{
    Hook();
    FState& S = State();
    if (S.World.Get() != World)
    {
        S.World = World;
        S.Snaps.Reset();
        S.DropWhy = TEXT("first run in this level");
    }
    // A caller held to paths is checked in full each time: what an incremental sweep reuses, and why, moves with every
    // actor and asset another team changes, which such a caller is not told of (Describe).
    bHeld = McpCapabilityPrincipal::ActiveRequestIsPathRestricted();
    if (bFull || bHeld)
    {
        DropAll(TEXT("full requested"));
    }
    const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
    TArray<FString> Prefixes = Caller && Caller->IsPathRestricted() ? Caller->AllowedPathPrefixes : TArray<FString>();
    Prefixes.Sort();
    const FString View = FString::Join(Prefixes, TEXT("\n"));
    if (View != S.View)
    {
        S.View = View;
        DropAll(TEXT("the last results were made for a caller with other paths"));
    }
    TArray<FBox> ChangeBoxes;
    TSet<TObjectKey<AActor>> ChangedKeys;
    TSet<TObjectKey<AActor>> Present;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        AActor* Actor = *It;
        if (!Actor)
        {
            continue;
        }
        const TObjectKey<AActor> Key(Actor);
        Present.Add(Key);
        const FSnap Now = SnapOf(Actor);
        FSnap* Before = S.Snaps.Find(Key);
        if (!Before || !SameSnap(*Before, Now) || S.Dirty.Contains(Key))
        {
            ChangedKeys.Add(Key);
            if (Before && Before->Box.IsValid)
            {
                ChangeBoxes.Add(Before->Box);
            }
            if (Now.Box.IsValid)
            {
                ChangeBoxes.Add(Now.Box);
            }
            S.Snaps.Add(Key, Now);
        }
    }
    for (auto It = S.Snaps.CreateIterator(); It; ++It)
    {
        if (!Present.Contains(It.Key()))
        {
            ChangedKeys.Add(It.Key());
            if (It.Value().Box.IsValid)
            {
                ChangeBoxes.Add(It.Value().Box);
            }
            It.RemoveCurrent();
        }
    }
    S.Dirty.Reset();
    Changed = ChangedKeys.Num();
    if (S.DropWhy.IsEmpty() && Changed > MaxChangedBeforeFull)
    {
        S.DropWhy = FString::Printf(TEXT("%d actors changed"), Changed);
    }
    if (!S.DropWhy.IsEmpty())
    {
        Reason = S.DropWhy;
        S.DropWhy.Reset();
        S.Cache.Reset();
        bFullRun = true;
        return;
    }
    for (auto It = S.Cache.CreateIterator(); It; ++It)
    {
        const FBox& Region = It.Value().Region;
        if (ChangedKeys.Contains(It.Key()) || ChangeBoxes.ContainsByPredicate([&Region](const FBox& Box) { return Region.IsValid && Region.Intersect(Box); }))
        {
            It.RemoveCurrent();
        }
    }
}

} // namespace McpAuditCache
