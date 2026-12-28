// Copyright (c) 2025 EngineWire Contributors
//
// The checks audit_placement runs, run on whatever a request changed. Spawn and set_transform judged their own actors,
// but an actor duplicated, scattered, snapped, re-meshed or spawned by any other capability (a light, a volume, a
// generated mesh, a level helper) answered a bare success, so an agent that never thought to run the audit left it
// sunk, floating, z-fighting or on the default grid material and moved on.

#include "Domains/ControlActor/Placement/Audit/McpChangeWatch.h"

#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/ControlActor/Placement/Audit/McpAuditFinding.h"
#include "Domains/ControlActor/Placement/Audit/McpChangeWatchNotes.h"
#include "Domains/ControlActor/Placement/Coplanar/McpCoplanarFaces.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/Level/Lifecycle/McpLevelMapCheck.h"
#include "GameFramework/Actor.h"

namespace
{
constexpr int32 WatchMaxChecked = 64;
constexpr int32 WatchMaxListed = 12;
} // namespace

namespace McpChangeWatch
{
void AddWarnings(const FString& RequestId, const TSharedPtr<FJsonObject>& Result)
{
    const FWatchNotes* const Notes = Result.IsValid() ? NotesOf(RequestId) : nullptr;
    if (!Notes || Notes->Touched.Num() + Notes->Copies.Num() == 0)
    {
        return;
    }
    // Judged on the shapes the call left: a part it reshaped keeps the bounds of its old shape until the frame ends.
    for (const TPair<TWeakObjectPtr<AActor>, FWatchBefore>& Pair : Notes->Touched)
    {
        if (AActor* Actor = Pair.Key.Get())
        {
            McpPlacement::McpRefreshBounds(Actor);
        }
    }
    TMap<AActor*, TSharedPtr<FJsonObject>> Rows; // judged together, so faces two changed actors share are found once
    TArray<FString> Content;
    TSet<const AActor*> Done; // judged, or named as another's twin: one warning covers the pair
    TArray<AActor*> Checked; // and given the engine's own Map Check, so its findings on what changed are said too
    int32 Changed = 0, Skipped = 0;
    // Whether an actor stands inside another is asked of all their triangles, filed anew after a load: half a second each among dense props.
    const double Until = FPlatformTime::Seconds() + 5.0;
    TArray<FString> Unchecked; // the first few past the cap or the time, by name, so a check of them can name them
    // Where it stands is judged when it moved, what it shows when that changed: a new material alone repeats no placement.
    const auto Consider = [&](AActor* Actor, const FWatchBefore& Before) {
        uint32 Where = 0, Drawn = 0;
        if (!IsValid(Actor) || Actor->IsHidden() || Done.Contains(Actor))
        {
            return;
        }
        McpContentAudit::Fingerprint(Actor, Where, Drawn);
        const bool bMoved = Before.bNew || Where != Before.Where;
        const bool bRedrawn = Before.bNew || Drawn != Before.Drawn;
        if (!bMoved && !bRedrawn)
        {
            return; // renamed, tagged, foldered: nothing it shows or where it stands moved
        }
        Done.Add(Actor);
        if (++Changed > WatchMaxChecked || FPlatformTime::Seconds() > Until)
        {
            ++Skipped;
            if (Unchecked.Num() < 8) Unchecked.Add(McpActorRef(Actor));
            return;
        }
        Checked.Add(Actor);
        // A copy on its original intersects it and shares every face with it; the duplicate warning says all of that.
        const AActor* Twin = bMoved ? McpContentAudit::FindTwin(Actor) : nullptr;
        if (Twin)
        {
            Content.Add(McpContentAudit::DuplicateIssue(Actor, Twin));
            Done.Add(Twin);
        }
        else if (const uint32* const Told = Notes->Reported.Find(Actor); bMoved && !(Told && (*Told == 0 || *Told == Where)))
        {
            Rows.Add(Actor, MakeShared<FJsonObject>());
            McpPlacement::FMcpPlacementVerdict Verdict{FString(), false, !Before.bNew && Actor->GetActorLocation().Equals(FVector(Before.Stood)) ? TOptional<double>(Before.Stood.W) : TOptional<double>()};
            McpPlacement::DescribePlacement(Actor, Rows[Actor], &Verdict);
        }
        TArray<McpContentAudit::FIssue> Issues;
        FString ContentError;
        if (bRedrawn && !McpContentAudit::FindUnfinished(Actor, Issues, ContentError))
        {
            Content.Add(FString::Printf(TEXT("'%s': the content checks did not run (%s)"), *McpActorRef(Actor), *ContentError));
        }
        for (const McpContentAudit::FIssue& Issue : Issues)
        {
            Content.Add(FString::Printf(TEXT("'%s': %s"), *McpActorRef(Actor), *Issue.Issue));
        }
    };
    for (const TPair<TWeakObjectPtr<AActor>, FWatchBefore>& Pair : Notes->Touched)
    {
        AActor* const Actor = Pair.Key.Get();
        Consider(Actor ? Actor : FindObject<AActor>(nullptr, *Pair.Value.Path), Pair.Value);
    }
    for (const TPair<FString, FWatchBefore>& Pair : Notes->Copies)
    {
        AActor* Copy = FindObject<AActor>(nullptr, *Pair.Key);
        if (Copy && !Notes->Touched.Contains(Copy))
        {
            Consider(Copy, Pair.Value);
        }
    }
    McpLevelHandlers::MapCheckActors(Checked, Content);
    McpCoplanar::AddCoplanarToRows(Rows, Result);
    TArray<FString> Found;
    for (const TPair<AActor*, TSharedPtr<FJsonObject>>& Row : Rows)
    {
        FString Warning;
        if (Row.Value->TryGetStringField(TEXT("placementWarning"), Warning) && !Warning.IsEmpty())
        {
            Found.Add(Warning);
        }
    }
    const bool bPlacement = Found.Num() > 0;
    Found.Append(Content);
    TellTogether(Found);
    if (Found.Num() == 0 && Skipped == 0)
    {
        return;
    }
    for (int32 Index = 0; Index < Found.Num() && Index < WatchMaxListed; ++Index)
    {
        McpHandlerUtils::AppendWarning(Result, Found[Index]);
    }
    TArray<FString> Unsaid;
    if (Found.Num() > WatchMaxListed)
    {
        Unsaid.Add(FString::Printf(TEXT("%d more problem(s) like these on the actors this call changed"), Found.Num() - WatchMaxListed));
    }
    if (Skipped > 0)
    {
        Unsaid.Add(FString::Printf(TEXT("%d of the %d actors it changed were not checked (%s%s)"), Skipped, Changed,
            *FString::Join(Unchecked, TEXT(", ")), Skipped > Unchecked.Num() ? TEXT(", ...") : TEXT("")));
    }
    if (Unsaid.Num() > 0)
    {
        McpHandlerUtils::AppendWarning(Result, FString::Join(Unsaid, TEXT("; ")) +
            TEXT(": control_actor audit_placement lists every problem in the level."));
    }
    if (bPlacement)
    {
        McpHandlerUtils::AppendWarning(Result, TEXT("A placement made on purpose drops out of these checks with the actor tag "
            "mcp.placement.ok; faces in one plane flicker whatever the intent."));
    }
}

void TellTogether(TArray<FString>& Lines)
{
    TArray<TPair<FString, TArray<FString>>> Said; // the words, and the names in front of them
    for (const FString& Line : Lines)
    {
        const int32 End = Line.StartsWith(TEXT("'")) ? Line.Find(TEXT("': ")) : INDEX_NONE;
        const FString Words = Line.Mid(End + 1);
        TPair<FString, TArray<FString>>* Known = Said.FindByPredicate([&Words](const TPair<FString, TArray<FString>>& Each) { return Each.Key == Words; });
        TArray<FString>& Names = Known ? Known->Value : Said.Emplace_GetRef(Words, TArray<FString>()).Value;
        if (End != INDEX_NONE)
        {
            Names.Add(Line.Left(End + 1));
        }
    }
    Lines.Reset();
    for (TPair<FString, TArray<FString>>& Each : Said)
    {
        const int32 More = Each.Value.Num() - 8;
        Each.Value.SetNum(FMath::Min(Each.Value.Num(), 8));
        Lines.Add(FString::Join(Each.Value, TEXT(", ")) + (More > 0 ? FString::Printf(TEXT(" and %d more"), More) : FString()) + Each.Key);
    }
}
} // namespace McpChangeWatch
