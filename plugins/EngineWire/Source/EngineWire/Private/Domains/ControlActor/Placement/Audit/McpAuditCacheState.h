// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/ControlActor/Placement/Audit/McpAuditCache.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"

// What audit_placement's incremental cache keeps between calls (McpAuditCache.cpp reads changes into it, and
// McpAuditCacheSession.cpp runs and keeps each actor's checks).
namespace McpAuditCache
{
struct FSnap
{
    uint32 Where = 0;
    uint32 Drawn = 0;
    uint32 Body = 0;
    FBox Box = FBox(ForceInit);
};

struct FCached
{
    TSharedRef<const FActorAudit> Audit;
    FBox Region;
};

struct FState
{
    TWeakObjectPtr<UWorld> World;
    TMap<TObjectKey<AActor>, FSnap> Snaps;
    TMap<TObjectKey<AActor>, FCached> Cache;
    TSet<TObjectKey<AActor>> Dirty; // told modified by the editor since the last call
    FString DropWhy = TEXT("first run");
    // The paths of the caller the results were made for: a check leaves out actors outside them (McpActorPlacementCheck),
    // so results are kept for one view only, and a caller with other paths starts again.
    FString View;
    bool bComputing = false; // the checks themselves are running: what they touch is no edit
    TArray<FDelegateHandle> Hooks;
};

/** The one cache of this editor session. */
FState& State();
/** Where Actor's parts stand, what they draw and how they collide, as hashes, and the box they fill. */
FSnap SnapOf(const AActor* Actor);
} // namespace McpAuditCache
