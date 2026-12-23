// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/ControlActor/Placement/Audit/McpAuditFinding.h"
#include "UObject/ObjectKey.h"

class AActor;
class UWorld;

// audit_placement re-run on only what a change can have touched (incremental re-verification). Each actor's
// checks read the actor itself and the other actors in one region: its own bounds widened by the touch margin and the
// column under it (the ground trace and the fall sweep reach a kilometre down). A cached result stays valid while no
// actor changed whose old or new bounds meet that region. What changed is found two ways: a hash of every actor's
// parts (where they stand, what they draw, how they collide), which catches a change made without the editor being
// told, and the editor's own modified and property-changed events, which catch the rest. An edited asset (a mesh, a
// material) can change any actor's result, so it drops the whole cache, as do undo, redo and a level change.
namespace McpAuditCache
{
/** One actor's audit_placement checks, before kinds, nameFilter, maxTilt and minSeverity are applied. */
struct FActorAudit
{
    TSharedPtr<FJsonObject> Entry; // DescribePlacement's fields
    FString VerdictKind;
    bool bHasWarning = false;
    bool bTilt = false; // OffVertical measured a lean (TiltDegrees, TiltUnits)
    double TiltDegrees = 0.0;
    double TiltUnits = 0.0;
    TArray<McpContentAudit::FIssue> Issues; // FindUnfinished's, without duplicate (a whole-level pass)
    FString ContentError;                   // set when the content rule set did not run
};

/** One audit_placement call's view of the cache: the world's changes are read when it starts. */
class FSession
{
public:
    /** bFull drops the cache first, so every actor is checked again. */
    FSession(UWorld* World, bool bFull);
    /** Runs the content checks of every one of Actors not cached in one pass of their rule set, for Of to take. */
    void Batch(TArrayView<AActor* const> Actors);
    /** Actor's checks: cached when nothing it reads changed, else run now and kept. */
    TSharedRef<const FActorAudit> Of(AActor* Actor);
    /** {mode: full|incremental, reused, recomputed, changed, reason?}: what this call reused and why; for a caller held to
     *  paths, always full, with no count of what changed and the same reason. */
    TSharedPtr<FJsonObject> Describe() const;

private:
    TSet<TObjectKey<AActor>> Seen;
    TMap<TObjectKey<AActor>, TPair<TArray<McpContentAudit::FIssue>, FString>> Batched;
    FString Reason;
    int32 Changed = 0;
    int32 Reused = 0;
    int32 Recomputed = 0;
    bool bFullRun = false;
    bool bHeld = false;
};

/** The box Actor's checks read other actors in, widened by Margin: its bounds, and the column under it. */
FBox ReadRegion(const FBox& Bounds, double Margin);
/** The touch margin of an actor with these bounds: the widest graze any placement check allows it, plus a unit. */
double TouchMargin(const FBox& Bounds);
} // namespace McpAuditCache
