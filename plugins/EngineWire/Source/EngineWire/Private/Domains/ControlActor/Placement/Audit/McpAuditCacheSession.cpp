// Copyright (c) 2025 EngineWire Contributors
//
// audit_placement's checks of one actor, run when the cache holds none (McpAuditCache.h): the placement verdict, the
// lean, and the content kinds, which run for every uncached actor of a call in one pass of their rule set.

#include "Domains/ControlActor/Placement/Audit/McpAuditCache.h"
#include "Domains/ControlActor/Placement/Audit/McpAuditCacheState.h"
#include "Domains/ControlActor/Placement/Audit/McpChangeWatch.h"

#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/ControlActor/Placement/McpPlacementTilt.h"
#include "GameFramework/Actor.h"

namespace McpAuditCache
{
FState& State()
{
    static FState Instance;
    return Instance;
}

void FSession::Batch(TArrayView<AActor* const> Actors)
{
    FState& S = State();
    TArray<const AActor*> Uncached;
    for (AActor* Actor : Actors)
    {
        if (!S.Cache.Contains(Actor) && !Batched.Contains(Actor))
        {
            Uncached.Add(Actor);
        }
    }
    TGuardValue<bool> Computing(S.bComputing, true);
    TArray<TArray<McpContentAudit::FIssue>> Issues;
    FString Error;
    const bool bRan = McpContentAudit::FindUnfinished(Uncached, Issues, Error);
    for (int32 I = 0; I < Uncached.Num(); ++I)
    {
        TPair<TArray<McpContentAudit::FIssue>, FString>& Ready = Batched.Add(Uncached[I]);
        if (bRan)
        {
            Ready.Key = MoveTemp(Issues[I]);
        }
        else
        {
            Ready.Value = Error;
        }
    }
}

TSharedRef<const FActorAudit> FSession::Of(AActor* Actor)
{
    FState& S = State();
    const TObjectKey<AActor> Key(Actor);
    const bool bFirst = !Seen.Contains(Key);
    Seen.Add(Key);
    if (const FCached* Hit = S.Cache.Find(Key))
    {
        Reused += bFirst ? 1 : 0;
        McpChangeWatch::NotePlacementReported(Actor); // as DescribePlacement notes it: the reply reports this actor too
        return Hit->Audit;
    }
    Recomputed += bFirst ? 1 : 0;
    TGuardValue<bool> Computing(S.bComputing, true);
    TSharedRef<FActorAudit> Audit = MakeShared<FActorAudit>();
    Audit->Entry = MakeShared<FJsonObject>();
    McpPlacement::FMcpPlacementVerdict Verdict;
    McpPlacement::DescribePlacement(Actor, Audit->Entry, &Verdict);
    Audit->VerdictKind = Verdict.Kind;
    Audit->bHasWarning = Audit->Entry->HasField(TEXT("placementWarning"));
    Audit->bTilt = McpPlacementTilt::OffVertical(Actor, Audit->TiltDegrees, Audit->TiltUnits);
    if (TPair<TArray<McpContentAudit::FIssue>, FString>* Ready = Batched.Find(Key))
    {
        Audit->Issues = MoveTemp(Ready->Key);
        Audit->ContentError = MoveTemp(Ready->Value);
        Batched.Remove(Key);
    }
    else
    {
        McpContentAudit::FindUnfinished(Actor, Audit->Issues, Audit->ContentError);
    }
    const FSnap* Snap = S.Snaps.Find(Key);
    const FBox Box = Snap ? Snap->Box : SnapOf(Actor).Box;
    S.Cache.Add(Key, {Audit, ReadRegion(Box, TouchMargin(Box))});
    return Audit;
}

TSharedPtr<FJsonObject> FSession::Describe() const
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("mode"), bFullRun ? TEXT("full") : TEXT("incremental"));
    Out->SetNumberField(TEXT("reused"), Reused);
    Out->SetNumberField(TEXT("recomputed"), Recomputed);
    if (bHeld)
    {
        // The same words each time; how many actors changed counts every team's.
        Out->SetStringField(TEXT("reason"), TEXT("a caller held to paths is checked in full each time"));
        return Out;
    }
    Out->SetNumberField(TEXT("changed"), Changed);
    if (!Reason.IsEmpty())
    {
        Out->SetStringField(TEXT("reason"), Reason);
    }
    return Out;
}
} // namespace McpAuditCache
