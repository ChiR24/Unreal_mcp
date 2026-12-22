// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include <atomic>

class AActor;
class UObject;
class UWorld;

// An engine that queries a level from a worker (traces, sweeps, overlaps, which take the physics scene's read lock as
// the engine's own async traces do) watches the part of the level it reads: any actor there modified, moved, spawned or
// deleted marks the work stale, so its answer is computed again rather than sent; and while the worker is inside a query
// (a Use), the world is not torn down under it nor garbage collected.
namespace McpAnytime
{
class ENGINEWIRE_API FWorldWatch
{
public:
    /** Game thread: watches Box of World until destroyed (on the game thread too). */
    FWorldWatch(UWorld* World, const FBox& Box);
    ~FWorldWatch();
    FWorldWatch(const FWorldWatch&) = delete;
    FWorldWatch& operator=(const FWorldWatch&) = delete;

    /** Whether something in the box changed since the watch began (game thread). */
    bool Changed() const { return bChanged || bGone.load(); }
    /** Whether the world was torn down: no query may run any more. */
    bool Gone() const { return bGone.load(); }

    /** A worker's span of queries: while one lives, garbage collection waits and the world's teardown waits for it to end.
        False (and nothing held) once the world is gone. Keep each short: a column of traces, not a whole search. */
    class ENGINEWIRE_API FUse
    {
    public:
        explicit FUse(FWorldWatch& Watch);
        ~FUse();
        explicit operator bool() const { return bHeld; }

    private:
        FWorldWatch& Watch;
        bool bHeld = false;
        void* Guard = nullptr; // an FGCScopeGuard
    };

private:
    void Note(const AActor* Actor);
    void Note(UObject* Object);
    bool Touches(const AActor* Actor) const;
    TWeakObjectPtr<UWorld> World;
    FBox Box;
    TSet<const AActor*> Inside; // the actors in the box when the watch began, compared by address only
    bool bChanged = false;
    std::atomic<bool> bGone{false};
    std::atomic<int32> Users{0};
    FDelegateHandle Modified, Moved, Added, Deleted, Cleanup;
};
} // namespace McpAnytime
