// Copyright (c) 2025 EngineWire Contributors
//
// compile_interior's corrections (McpInterior.h): when no layout holds every rule, the nearest rooms that do. A
// correction loosens or drops rules, each change at a cost:
//   near    loosened a walkway further (room for a person between); facing: the other anywhere its line ahead meets
//           (no cone; Aim still turns it square on); a corner: a wall; a front reached: reached beside it; a place or
//           relation may be dropped. fit, doors, a piece's size and a reach at a side are never changed. A loosening
//           costs less than a drop, a change of how a piece is used more than a change of distance or angle.
// The cheapest correction is found by implicit hitting sets (weighted MaxSAT as MaxHS solves it, Davies and Bacchus
// 2011): every set of rules the room cannot hold together (an unsatisfiable core, as Solve names one, shrunk) must have
// one of its rules made weaker, so a correction is a hitting set of the cores. The cheapest hitting set of the cores
// found so far is solved for on a small CP-SAT model over the changes alone; the room asked with it is solved (its walk
// included); no layout gives one more core, a layout ends the search: that hitting set is the cheapest correction of
// all, so minimal (keeping any one of its rules stricter would be cheaper still, so leaves no layout). It is then
// blocked (one of its rules held stricter) and the next cheapest asked for, minimal correction sets in cost order (the
// duals of the cores, as MARCO, Liffiton et al. 2016, enumerates them). Each is laid and walked on the nav mesh as a
// room asked so, and kept only when every piece is reached.
#include "Domains/Environment/Interiors/McpInteriorModelPrivate.h"

#include "Foundation/Solvers/Anytime/McpAnytime.h"
#include "HAL/PlatformTime.h"

namespace McpInterior
{
namespace
{
int32 IndexIn(const FString& Rule) { return FCString::Atoi(*Rule.Mid(Rule.Find(TEXT("(")) + 1)); }

int32 CostOf(const FString& Rule, EChange Change)
{
    if (Change == EChange::Kept) return 0;
    if (Rule.StartsWith(TEXT("reach("))) return 3;
    if (Rule.StartsWith(TEXT("place("))) return Change == EChange::Loosened ? 2 : 4;
    return Change == EChange::Loosened ? 2 : 5;
}

// Whether a rule has a loosening short of a drop.
bool Loosens(const FLayoutSpec& Spec, const FString& Rule)
{
    const int32 Index = IndexIn(Rule);
    if (Rule.StartsWith(TEXT("place("))) return Spec.Items.IsValidIndex(Index) && Spec.Items[Index].Place == EPlace::Corner;
    if (Rule.StartsWith(TEXT("reach("))) return Spec.Items.IsValidIndex(Index) && Spec.Items[Index].bFront;
    return Spec.Relations.IsValidIndex(Index) && (Spec.Relations[Index].Kind == TEXT("near") || Spec.Relations[Index].Degrees < 90.0);
}

FString NameOf(const FLayoutSpec& Spec, int32 Item) { return Spec.Items.IsValidIndex(Item) ? Spec.Items[Item].Name : FString(); }

// A relation's text as asked with its bound: A near B within N, A facing B within D (degrees; 45 is left unsaid).
FString RelationText(const FLayoutSpec& Spec, const FRelation& Rel)
{
    const FString Head = NameOf(Spec, Rel.Subject) + TEXT(" ") + Rel.Kind + TEXT(" ") + NameOf(Spec, Rel.Object);
    if (Rel.Kind == TEXT("near")) return Head + FString::Printf(TEXT(" within %.0f"), Rel.Within);
    return Rel.Degrees == 45.0 ? Head : Head + FString::Printf(TEXT(" within %.0f"), Rel.Degrees);
}
} // namespace

FLayoutSpec Corrected(const FLayoutSpec& Spec, const TMap<FString, EChange>& Changes, TArray<FString>* OutRelations, TArray<int32>* OutKept)
{
    FLayoutSpec Out = Spec;
    TArray<int32> Dropped;
    for (const TPair<FString, EChange>& One : Changes)
    {
        const int32 Index = IndexIn(One.Key);
        if (One.Key.StartsWith(TEXT("place(")) && Out.Items.IsValidIndex(Index))
        {
            Out.Items[Index].Place = One.Value == EChange::Loosened ? EPlace::Wall : EPlace::Any;
        }
        else if (One.Key.StartsWith(TEXT("reach(")) && Out.Items.IsValidIndex(Index))
        {
            Out.Items[Index].bFront = false;
        }
        else if (One.Key.StartsWith(TEXT("relation(")) && Out.Relations.IsValidIndex(Index))
        {
            FRelation& Rel = Out.Relations[Index];
            if (One.Value == EChange::Dropped) Dropped.Add(Index);
            else if (Rel.Kind == TEXT("near")) Rel.Within += Spec.Room.WalkwayCm;
            else Rel.Degrees = 90.0;
            Rel.Text = RelationText(Out, Rel);
        }
    }
    for (int32 K = 0; K < Out.Relations.Num(); ++K)
    {
        if (OutRelations) OutRelations->Add(Dropped.Contains(K) ? FString() : Out.Relations[K].Text);
        if (OutKept && !Dropped.Contains(K)) OutKept->Add(K);
    }
    Dropped.Sort([](int32 A, int32 B) { return A > B; });
    for (const int32 Index : Dropped) Out.Relations.RemoveAt(Index);
    return Out;
}

FString DescribeChange(const FLayoutSpec& Spec, const FString& Rule, EChange Change)
{
    const int32 Index = IndexIn(Rule);
    if (Change == EChange::Dropped) return TEXT("dropped: ") + Describe(Spec, Rule);
    if (Rule.StartsWith(TEXT("place("))) return FString::Printf(TEXT("'%s' set against a wall, not in a corner"), *NameOf(Spec, Index));
    if (Rule.StartsWith(TEXT("reach("))) return FString::Printf(TEXT("'%s' walked to beside it, not at its front"), *NameOf(Spec, Index));
    if (!Spec.Relations.IsValidIndex(Index)) return Rule;
    const FRelation& Rel = Spec.Relations[Index];
    if (Rel.Kind == TEXT("near"))
    {
        return FString::Printf(TEXT("'%s' within %.0f cm of '%s', not %.0f (a %.0f cm walkway further)"), *NameOf(Spec, Rel.Subject), Rel.Within + Spec.Room.WalkwayCm,
                               *NameOf(Spec, Rel.Object), Rel.Within, Spec.Room.WalkwayCm);
    }
    return FString::Printf(TEXT("'%s' faces '%s' wherever its line ahead meets it, not only within %.0f degrees of its front"), *NameOf(Spec, Rel.Subject), *NameOf(Spec, Rel.Object), Rel.Degrees);
}

namespace
{
// A rule the corrections may change, and its literals in the hitting-set model.
struct FChoice
{
    FString Rule;
    int32 Kept = INDEX_NONE, Loose = INDEX_NONE, Drop = INDEX_NONE;
};

TArray<FChoice> Choices(const FLayoutSpec& Spec)
{
    TArray<FChoice> Out;
    for (int32 I = 0; I < Spec.Items.Num(); ++I)
    {
        if (Spec.Items[I].Place != EPlace::Any) Out.Add({FString::Printf(TEXT("place(%d)"), I)});
        if (Spec.Items[I].bFront) Out.Add({FString::Printf(TEXT("reach(%d)"), I)});
    }
    for (int32 K = 0; K < Spec.Relations.Num(); ++K) Out.Add({FString::Printf(TEXT("relation(%d)"), K)});
    return Out;
}

// The cheapest set of changes that weakens a rule of every core and holds a rule of every blocked correction stricter;
// false when there is none. bOptimal: proved the cheapest.
bool Cheapest(const FLayoutSpec& Spec, TArray<FChoice> Rules, const TArray<TMap<FString, EChange>>& Cores, const TArray<TMap<FString, EChange>>& Blocked,
              TMap<FString, EChange>& Out, bool& bOptimal)
{
    McpCpSat::FModel M;
    McpCpSat::FExpr Cost;
    for (FChoice& One : Rules)
    {
        One.Kept = M.NewBool();
        TArray<int32> States{One.Kept};
        if (Loosens(Spec, One.Rule)) States.Add(One.Loose = M.NewBool());
        if (!One.Rule.StartsWith(TEXT("reach("))) States.Add(One.Drop = M.NewBool());
        M.ExactlyOne(States);
        if (One.Loose != INDEX_NONE) Cost.Add(One.Loose, CostOf(One.Rule, EChange::Loosened));
        if (One.Drop != INDEX_NONE) Cost.Add(One.Drop, CostOf(One.Rule, EChange::Dropped));
    }
    const auto Find = [&Rules](const FString& Rule) { return Rules.FindByPredicate([&](const FChoice& One) { return One.Rule == Rule; }); };
    for (const TMap<FString, EChange>& Core : Cores)
    {
        TArray<int32> Weaker; // each rule of the core made weaker than it stood when the core was found
        for (const TPair<FString, EChange>& One : Core)
        {
            const FChoice* Choice = Find(One.Key);
            if (!Choice) continue;
            if (One.Value == EChange::Kept) Weaker.Add(McpCpSat::Not(Choice->Kept));
            else if (One.Value == EChange::Loosened && Choice->Drop != INDEX_NONE) Weaker.Add(Choice->Drop);
        }
        if (Weaker.Num() == 0) return false; // a core of rules never changed: no correction holds
        M.BoolOr(Weaker);
    }
    for (const TMap<FString, EChange>& Found : Blocked)
    {
        TArray<int32> Stricter;
        for (const TPair<FString, EChange>& One : Found)
        {
            const FChoice* Choice = Find(One.Key);
            if (!Choice) continue;
            Stricter.Add(Choice->Kept);
            if (One.Value == EChange::Dropped && Choice->Loose != INDEX_NONE) Stricter.Add(Choice->Loose);
        }
        M.BoolOr(Stricter);
    }
    M.Minimize(Cost);
    McpCpSat::FParams Params;
    Params.Seconds = 2.0;
    Params.Workers = 1;
    const McpCpSat::FResult R = McpCpSat::Solve(M, Params);
    if (!R.HasSolution()) return false;
    bOptimal = R.Status == McpCpSat::EStatus::Optimal;
    Out.Reset();
    for (const FChoice& One : Rules)
    {
        if (One.Loose != INDEX_NONE && R.True(One.Loose)) Out.Add(One.Rule, EChange::Loosened);
        if (One.Drop != INDEX_NONE && R.True(One.Drop)) Out.Add(One.Rule, EChange::Dropped);
    }
    return true;
}
} // namespace

TArray<FCorrection> Correct(const FLayoutSpec& Spec, const TArray<FAsked>& Asked, const TArray<AActor*>& Obstacles, int32 Rounds, int32 Count, double Seconds,
                            TArray<FString>* OutTried)
{
    // What each set of changes tried came to, as the caller reads it.
    const auto Note = [&](const TMap<FString, EChange>& Changes, const FString& Came) {
        TArray<FString> Said;
        for (const TPair<FString, EChange>& Change : Changes) Said.Add(DescribeChange(Spec, Change.Key, Change.Value));
        if (OutTried && Changes.Num() > 0) OutTried->Add(FString::Join(Said, TEXT("; ")) + TEXT(": ") + Came);
    };
    TArray<FCorrection> Out;
    const double Ends = FPlatformTime::Seconds() + Seconds, WaitedAt = McpAnytime::WaitedSeconds(); // solving time (McpAnytime.h)
    const TArray<FChoice> Rules = Choices(Spec);
    TArray<TMap<FString, EChange>> Cores, Blocked;
    TArray<FWalkCut> Learned; // the walk's cuts hold in every layout of the room, so they serve every solve
    TMap<FString, EChange> Changes;
    bool bOptimal = true, bExact = true; // bExact: no room left undecided, so the hitting sets' order is the costs'
    while (Out.Num() < Count)
    {
        // The room asked with the changes: a layout is a correction; no layout, a core of the changed room's rules
        // (named as the room asked names them, with how each stood).
        TArray<int32> Kept;
        FLayoutSpec One = Corrected(Spec, Changes, nullptr, &Kept);
        // Each room the time a solve of the room asked has, within what is left.
        One.BudgetSeconds = FMath::Min(Spec.BudgetSeconds, McpAnytime::SolveLeft(Ends, WaitedAt));
        if (One.BudgetSeconds < 0.25) break;
        const FLayout Tried = Solve(One, {}, {}, &Learned, false);
        if (Tried.Outcome == EOutcome::Impossible)
        {
            TMap<FString, EChange>& Core = Cores.AddDefaulted_GetRef();
            for (const FString& Rule : Tried.Conflict)
            {
                const int32 Index = IndexIn(Rule);
                const FString Asked_ = Rule.StartsWith(TEXT("relation(")) && Kept.IsValidIndex(Index) ? FString::Printf(TEXT("relation(%d)"), Kept[Index]) : Rule;
                Core.Add(Asked_, Changes.Contains(Asked_) ? Changes[Asked_] : EChange::Kept);
            }
            Note(Changes, TEXT("no layout"));
        }
        else if (Tried.Outcome == EOutcome::Timeout && Changes.Num() > 0)
        {
            // Undecided in its time: set aside like a correction found, and what follows no longer proved cheapest or
            // minimal (this one might have held, and be cheaper, or a subset of one found after it).
            Blocked.Add(Changes);
            bExact = false;
            Note(Changes, FString::Printf(TEXT("undecided in %.1f s"), One.BudgetSeconds));
        }
        else if (Tried.Outcome != EOutcome::Layout || Changes.Num() == 0)
        {
            break; // the solver failed, or the room holds as asked (only the nav mesh can tell otherwise)
        }
        else
        {
            Blocked.Add(Changes);
            FCorrection Found;
            Found.Changes = Changes;
            Found.bCheapest = Found.bMinimal = bOptimal && bExact;
            for (const TPair<FString, EChange>& Change : Changes)
            {
                Found.Cost += CostOf(Change.Key, Change.Value);
                Found.Said.Add(DescribeChange(Spec, Change.Key, Change.Value));
            }
            Found.Spec = Corrected(Spec, Changes, &Found.Relations);
            Found.Spec.BudgetSeconds = FMath::Min(Spec.BudgetSeconds, McpAnytime::SolveLeft(Ends, WaitedAt));
            if (Found.Spec.BudgetSeconds < 0.25) break;
            Found.Layout = SolveInEngine(Found.Spec, Asked, Obstacles, Rounds, Found.Nav);
            const bool bWalked = Found.Layout.Outcome == EOutcome::Layout && Found.Nav.Why.IsEmpty() && !Found.Nav.Reached.Contains(false);
            if (!bWalked)
            {
                const int32 Short = Found.Layout.Outcome != EOutcome::Layout ? INDEX_NONE : Found.Nav.Reached.FilterByPredicate([](bool b) { return !b; }).Num();
                Note(Changes, Short == INDEX_NONE ? TEXT("laid on the solver's grid, not again in its time with the nav mesh")
                                                  : !Found.Nav.Why.IsEmpty() ? TEXT("the nav mesh could not be built: ") + Found.Nav.Why
                                                                             : FString::Printf(TEXT("laid, but the nav mesh reaches %d piece(s) short"), Short));
            }
            if (bWalked) Out.Add(MoveTemp(Found));
        }
        if (!Cheapest(Spec, Rules, Cores, Blocked, Changes, bOptimal)) break;
    }
    return Out;
}
} // namespace McpInterior
