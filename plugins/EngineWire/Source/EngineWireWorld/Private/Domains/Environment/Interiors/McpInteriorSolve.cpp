// Copyright (c) 2025 EngineWire Contributors
//
// compile_interior's solve and its reading (McpInterior.h). Parts of the room are solved on their own first (each item,
// each related pair, each item with its neighbours): a part with no layout proves the room has none. Then the whole:
// with every rule assumed, CP-SAT either lays the room, minimising the soft goals, and the walk is checked on it
// (cut-sets back while it fails), or answers infeasible with a subset of the assumptions that is; that subset is then
// shrunk one rule at a time (a rule whose removal leaves the rest infeasible is not needed) while the budget lasts.
// A pose is read off the solution in whole cm and its contacts made exact: a side the solver put on a wall is moved flush
// to the wall's true place (the room is floored to whole cm, the pieces rounded up).

#include "Domains/Environment/Interiors/McpInteriorModelPrivate.h"

#include "HAL/PlatformTime.h"

namespace McpInterior
{
FString Describe(const FLayoutSpec& Spec, const FString& Rule)
{
    const int32 Open = Rule.Find(TEXT("("));
    const int32 Index = Open == INDEX_NONE ? INDEX_NONE : FCString::Atoi(*Rule.Mid(Open + 1));
    if (Rule == TEXT("fit")) return TEXT("no two pieces share floor");
    if (Rule == TEXT("doors")) return FString::Printf(TEXT("%.0f cm kept clear inside each door, and a %.0f cm square to come in on"), Spec.Room.DoorClearCm, Spec.Room.WalkwayCm);
    if (Rule.StartsWith(TEXT("reach(")) && Spec.Items.IsValidIndex(Index)) return FString::Printf(TEXT("a person (%.0f cm walkway) stands %s '%s', walked to from a door"), Spec.Room.WalkwayCm, Spec.Items[Index].bFront ? TEXT("at the front of") : TEXT("beside"), *Spec.Items[Index].Name);
    if (Rule.StartsWith(TEXT("size(")) && Spec.Items.IsValidIndex(Index)) return FString::Printf(TEXT("'%s' (%.0f x %.0f cm) fits on the floor at some quarter turn"), *Spec.Items[Index].Name, 2.0 * Spec.Items[Index].Half.X, 2.0 * Spec.Items[Index].Half.Y);
    if (Rule.StartsWith(TEXT("place(")) && Spec.Items.IsValidIndex(Index)) return FString::Printf(TEXT("'%s' fits the room where it is asked to stand"), *Spec.Items[Index].Name);
    if (Rule.StartsWith(TEXT("relation(")) && Spec.Relations.IsValidIndex(Index)) return Spec.Relations[Index].Text;
    return Rule;
}

FVector2D FrontSpot(const FLayoutSpec& Spec, const FPose& Pose)
{
    const FVector2D Front(FMath::Cos(Pose.Foot.Yaw), FMath::Sin(Pose.Foot.Yaw));
    return Pose.Foot.Center + Front * (Pose.Foot.Half.X + 0.5 * Spec.Room.WalkwayCm);
}

namespace
{
FPose Read(const FBuilt& B, const FLayoutSpec& Spec, const McpCpSat::FResult& R, int32 I)
{
    FPose Out;
    for (int32 Q = 0; Q < 4; ++Q) Out.Turn = R.True(B.R[I][Q]) ? Q : Out.Turn;
    Out.Corner = FIntPoint(static_cast<int32>(R.Value(B.X[I])), static_cast<int32>(R.Value(B.Y[I])));
    const FVector2D Half = Spec.Items[I].Half;
    const bool bOdd = Out.Turn % 2 == 1;
    const FIntPoint Ext = bOdd ? FIntPoint(B.Size[I].Y, B.Size[I].X) : B.Size[I];
    const FVector2D Real = bOdd ? FVector2D(2 * Half.Y, 2 * Half.X) : 2 * Half;
    const auto Axis = [](int32 At, int32 Ext, int32 Room, double Real, double Lo, double Hi) {
        return At == 0 ? Lo + 0.5 * Real : At + Ext == Room ? Hi - 0.5 * Real : Lo + At + 0.5 * Ext;
    };
    Out.Foot.Center = FVector2D(Axis(Out.Corner.X, Ext.X, B.W, Real.X, Spec.Room.Min.X, Spec.Room.Max.X),
                                Axis(Out.Corner.Y, Ext.Y, B.D, Real.Y, Spec.Room.Min.Y, Spec.Room.Max.Y));
    Out.Foot.Half = Half;
    Out.Foot.Yaw = Out.Turn * 0.5 * DOUBLE_PI;
    return Out;
}

TArray<int32> LiteralsOf(const FBuilt& B, const TArray<FString>& Names)
{
    TArray<int32> Out;
    for (const FString& Name : Names) Out.Add(B.RuleLiterals[B.Rules.IndexOfByKey(Name)]);
    return Out;
}

FLayout SolveWhole(const FLayoutSpec& Spec, const TArray<FCut>& Cuts, const TArray<FPose>& Hint, bool bCost, TArray<FWalkCut>& WalkCuts)
{
    FLayout Out;
    const double Began = FPlatformTime::Seconds();
    const int32 W = FMath::FloorToInt(Spec.Room.Max.X - Spec.Room.Min.X + 1e-6), D = FMath::FloorToInt(Spec.Room.Max.Y - Spec.Room.Min.Y + 1e-6);
    for (int32 I = 0; I < Spec.Items.Num(); ++I)
    {
        const FIntPoint S = SizeOf(Spec.Items[I]);
        if (!(S.X <= W && S.Y <= D) && !(S.Y <= W && S.X <= D))
        {
            Out.Outcome = EOutcome::Impossible;
            Out.Conflict = {FString::Printf(TEXT("size(%d)"), I)};
            Out.bMinimal = true;
            Out.Why = Describe(Spec, Out.Conflict[0]) + TEXT(": it is larger than the room");
            return Out;
        }
    }
    // CP-SAT lays the room, the walk is checked on what it laid, and each piece not walked to adds a cut-set; then again,
    // from the last layout, until the walk passes. That is first done for any layout (no objective: CP-SAT stops at its
    // first), so a layout that walks is in hand early; then, when bCost, the soft goals are minimised from it with the
    // budget left, the walk checked again on what that lays, and the layout that walked kept if time runs out.
    const FWalk Walk = WalkGrid(Spec, W, D);
    TArray<FPose> From = Hint, Walked;
    double WalkedCost = 0.0;
    bool bMinimising = false;
    McpCpSat::FParams Params;
    Params.Seed = Spec.Seed;
    Params.Workers = FMath::Clamp(FPlatformMisc::NumberOfCoresIncludingHyperthreads(), 1, 8);
    // No LP relaxation: the model is hundreds of small no-overlaps, which the LP barely tightens; on the 30 benchmark
    // rooms' slowest models (5.8.3, OR-Tools 9.12) the solve time fell by about 40% without it.
    Params.LinearizationLevel = 0;
    const double Ends = Began + Spec.BudgetSeconds;
    FBuilt B;
    McpCpSat::FResult First;
    for (;;)
    {
        B = Build(Spec, Cuts, Walk, WalkCuts);
        if (bMinimising) B.M.Minimize(B.Cost);
        for (int32 I = 0; I < From.Num() && I < Spec.Items.Num(); ++I)
        {
            B.M.Hint(B.X[I], From[I].Corner.X);
            B.M.Hint(B.Y[I], From[I].Corner.Y);
            for (int32 Q = 0; Q < 4; ++Q) B.M.Hint(B.R[I][Q], From[I].Turn == Q ? 1 : 0);
        }
        B.M.SetAssumptions(B.RuleLiterals);
        Params.Seconds = Ends - FPlatformTime::Seconds();
        if (Params.Seconds < 0.05)
        {
            First.Status = McpCpSat::EStatus::Unknown;
            break;
        }
        First = McpCpSat::Solve(B.M, Params);
        if (!First.HasSolution()) break;
        From.Reset();
        for (int32 I = 0; I < Spec.Items.Num(); ++I) From.Add(Read(B, Spec, First, I));
        if (Walks(B, Spec, Walk, First, WalkCuts))
        {
            if (bMinimising || !bCost) break;
            Walked = From;
            WalkedCost = First.Evaluate(B.Cost);
            bMinimising = true;
            continue;
        }
        ++Out.WalkCuts;
    }
    Out.Seconds = FPlatformTime::Seconds() - Began;
    const bool bLaid = First.HasSolution() && (bMinimising || !bCost);
    if (bLaid || Walked.Num() > 0)
    {
        Out.Outcome = EOutcome::Layout;
        Out.bOptimal = bLaid && bCost && First.Status == McpCpSat::EStatus::Optimal;
        Out.Objective = 0.5 * (bLaid ? (bCost ? First.Objective : First.Evaluate(B.Cost)) : WalkedCost);
        Out.Chosen = bLaid ? From : Walked;
        Aim(Spec, Out.Chosen);
        return Out;
    }
    if (First.Status != McpCpSat::EStatus::Infeasible)
    {
        Out.Outcome = First.Status == McpCpSat::EStatus::Unknown ? EOutcome::Timeout : EOutcome::Error;
        Out.Why = First.Status == McpCpSat::EStatus::Unknown ? FString::Printf(TEXT("no layout found within %.1f s (%d walk cuts)"), Spec.BudgetSeconds, Out.WalkCuts)
                                                             : FString::Printf(TEXT("CP-SAT answered %s: %s"), McpCpSat::StatusName(First.Status), *First.Why);
        return Out;
    }
    // The core, then shrunk: drop a rule and solve with the rest assumed; still infeasible means it was not needed.
    Out.Outcome = EOutcome::Impossible;
    for (const int32 Literal : First.Core)
    {
        const int32 Index = B.RuleLiterals.IndexOfByKey(Literal);
        if (Index != INDEX_NONE) Out.Conflict.Add(B.Rules[Index]);
    }
    if (Out.Conflict.Num() == 0) Out.Conflict = B.Rules;
    Out.bMinimal = true;
    B.M.ClearHints();
    const double Deadline = Began + Spec.BudgetSeconds;
    for (int32 Index = 0; Index < Out.Conflict.Num();)
    {
        TArray<FString> Without = Out.Conflict;
        Without.RemoveAt(Index);
        Params.Seconds = Deadline - FPlatformTime::Seconds();
        if (Params.Seconds < 0.05)
        {
            Out.bMinimal = false;
            break;
        }
        B.M.SetAssumptions(LiteralsOf(B, Without));
        const McpCpSat::FResult Try = McpCpSat::Solve(B.M, Params);
        if (Try.Status == McpCpSat::EStatus::Infeasible)
        {
            Out.Conflict = Without;
            continue;
        }
        Out.bMinimal &= Try.HasSolution();
        ++Index;
    }
    TArray<FString> Said;
    for (const FString& Rule : Out.Conflict) Said.Add(Describe(Spec, Rule));
    Out.Why = TEXT("these cannot all hold: ") + FString::Join(Said, TEXT("; "));
    Out.Seconds = FPlatformTime::Seconds() - Began;
    return Out;
}

// A rule of a part, whose items stand for Items' and whose relations for Relations', as the whole room names it.
FString Whole(const FString& Rule, const TArray<int32>& Items, const TArray<int32>& Relations)
{
    const int32 Open = Rule.Find(TEXT("("));
    if (Open == INDEX_NONE) return Rule;
    const int32 Index = FCString::Atoi(*Rule.Mid(Open + 1));
    const TArray<int32>& Map = Rule.StartsWith(TEXT("relation(")) ? Relations : Items;
    return FString::Printf(TEXT("%s(%d)"), *Rule.Left(Open), Map.IsValidIndex(Index) ? Map[Index] : Index);
}
} // namespace

FLayout Solve(const FLayoutSpec& Spec, const TArray<FCut>& Cuts, const TArray<FPose>& Hint, TArray<FWalkCut>* Learned, bool bCost)
{
    TArray<FWalkCut> Own;
    TArray<FWalkCut>& WalkCuts = Learned ? *Learned : Own;
    if (Cuts.Num() > 0 || Hint.Num() > 0 || Spec.Break.IsSet()) return SolveWhole(Spec, Cuts, Hint, bCost, WalkCuts);
    // First parts of the room on their own. Each part relaxes the whole (fewer items, the same room and rules), so a part with no layout proves the room has none, and its conflict, shrunk on a model
    // of one or two items, comes in milliseconds where the whole model can take far longer to prove it.
    const double Began = FPlatformTime::Seconds();
    // The parts: each item alone, each two items a relation joins with every relation between them, and each item with
    // all it relates to (up to four items) with every relation among them.
    TArray<TArray<int32>> Parts;
    for (int32 I = 0; I < Spec.Items.Num(); ++I)
    {
        Parts.Add({I});
        TArray<int32> Star{I};
        for (const FRelation& Rel : Spec.Relations)
        {
            const int32 Other = Rel.Subject == I ? Rel.Object : Rel.Object == I ? Rel.Subject : INDEX_NONE;
            if (Other == INDEX_NONE || Other == I) continue;
            Parts.AddUnique(I < Other ? TArray<int32>{I, Other} : TArray<int32>{Other, I});
            Star.AddUnique(Other);
        }
        Star.Sort();
        if (Star.Num() > 2 && Star.Num() <= 4) Parts.AddUnique(Star);
    }
    // A part that runs out of time proves nothing, so each gets a short budget (the walk's cuts it learns still serve
    // the whole), and all of them at most three tenths of the room's.
    const double PartsEnd = Began + 0.3 * Spec.BudgetSeconds;
    for (const TArray<int32>& Items : Parts)
    {
        if (FPlatformTime::Seconds() > PartsEnd) break;
        FLayoutSpec Small = Spec;
        Small.Items.Reset();
        for (const int32 I : Items) Small.Items.Add(Spec.Items[I]);
        Small.Relations.Reset();
        TArray<int32> Relations;
        for (int32 K = 0; K < Spec.Relations.Num(); ++K)
        {
            FRelation Rel = Spec.Relations[K];
            Rel.Subject = Items.IndexOfByKey(Rel.Subject);
            Rel.Object = Items.IndexOfByKey(Rel.Object);
            if (Rel.Subject == INDEX_NONE || Rel.Object == INDEX_NONE) continue;
            Small.Relations.Add(Rel);
            Relations.Add(K);
        }
        Small.BudgetSeconds = FMath::Min(PartsEnd - FPlatformTime::Seconds(), FMath::Min(1.0, 0.1 * Spec.BudgetSeconds));
        // Whether it can be laid at all; the walk's cuts it learns hold for the whole room (on the same grid), read
        // with the whole room's item numbers.
        TArray<FWalkCut> PartCuts;
        const FLayout Tried = SolveWhole(Small, {}, {}, false, PartCuts);
        for (FWalkCut& Cut : PartCuts)
        {
            Cut.Item = Items[Cut.Item];
            WalkCuts.Add(MoveTemp(Cut));
        }
        if (Tried.Outcome != EOutcome::Impossible) continue;
        FLayout Out = Tried;
        TArray<FString> Said;
        for (FString& Rule : Out.Conflict)
        {
            Rule = Whole(Rule, Items, Relations);
            Said.Add(Describe(Spec, Rule));
        }
        Out.Why = TEXT("these cannot all hold: ") + FString::Join(Said, TEXT("; "));
        Out.Seconds = FPlatformTime::Seconds() - Began;
        return Out;
    }
    FLayoutSpec Rest = Spec;
    Rest.BudgetSeconds = FMath::Max(0.5, Spec.BudgetSeconds - (FPlatformTime::Seconds() - Began));
    FLayout Out = SolveWhole(Rest, {}, {}, bCost, WalkCuts);
    Out.Seconds = FPlatformTime::Seconds() - Began;
    return Out;
}
} // namespace McpInterior
