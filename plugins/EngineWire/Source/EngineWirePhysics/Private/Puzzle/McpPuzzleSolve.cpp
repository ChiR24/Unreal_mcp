// Copyright (c) 2025 EngineWire Contributors
//
// The puzzle's search (McpPuzzlePlan.h): the shortest plan from clingo, the conflict shrunk to the elements it needs,
// and the plan replayed independently against the proven moves, step by step: a shut gate, a crate, a plate or a
// standing plank in a move's way fails it, as the program's facts say.

#include "Puzzle/McpPuzzlePlan.h"


namespace McpPuzzle
{
namespace
{
struct FState
{
    int32 Player = 0;
    TArray<int32> Crate;   // a platform, or -1 - plate for a crate on a plate
    TSet<int32> Dropped;   // bridges down
};

bool Pressed(const FState& S, int32 Plate) { return S.Crate.Contains(-1 - Plate); }

/** A shut gate stands between A and B, or (Jumped 1 a jump, 2 a crate step jump) a shut gate's wall, a crate, a plate
 *  or a standing plank is in the jump's way. */
bool Blocked(const FSpec& Spec, const FMoves& M, const FState& S, int32 A, int32 B, int32 Jumped)
{
    const bool bStep = Jumped == 2;
    for (const FGate& G : Spec.Gates)
    {
        const bool bHere = (G.A == A && G.B == B) || (G.A == B && G.B == A) || (Jumped > 0 && Crosses(Spec, M, A, B, bStep, G.A, G.B));
        if (bHere && G.Plates.ContainsByPredicate([&S](int32 Q) { return !Pressed(S, Q); }))
        {
            return true;
        }
    }
    if (Jumped == 0)
    {
        return false;
    }
    bool bInWay = PadBlocks(Spec, M, A, B, bStep);
    for (int32 C = 0; C < S.Crate.Num() && !bInWay; ++C)
    {
        bInWay = CrateBlocks(Spec, M, A, B, bStep, C, S.Crate[C]);
    }
    for (int32 R = 0; R < Spec.Bridges.Num() && !bInWay; ++R)
    {
        const FBridge& Br = Spec.Bridges[R];
        const FBridgeFit Fit = BridgeOf(Spec, Br.A, Br.B, Br.Length);
        bInWay = !S.Dropped.Contains(R) && Fit.bFits && PlankInWay(Spec, M, A, B, bStep, Br.A, Br.B, Fit.Length);
    }
    return bInWay;
}

/** A pressed plate drops its bridge for good, unless a gate's wall stands where its plank falls (it never comes to rest). */
void Drop(const FSpec& Spec, const FMoves& M, FState& S)
{
    for (int32 R = 0; R < Spec.Bridges.Num(); ++R)
    {
        const FBridge& Br = Spec.Bridges[R];
        const double Reach = M.G(Br.A, Br.B).Dist + BridgeOf(Spec, Br.A, Br.B, Br.Length).Overlap.Hi;
        if (Pressed(S, Br.Plate) && !Spec.Gates.ContainsByPredicate([&](const FGate& G) { return PlankMeetsWall(Spec, M, Br.A, Br.B, Reach, G.A, G.B); }))
        {
            S.Dropped.Add(R);
        }
    }
}

int32 Location(const FString& Text) { return Text.StartsWith(TEXT("pt(")) ? -1 - Number(Text.Mid(3)) : Number(Text.Mid(3)); }

/** The plan's actions in time order, each with where it starts from, the crate a step jump stands on and the bridge crossed. */
TArray<FAction> SolvePlan(const FSpec& Spec, const TArray<McpAsp::FAtom>& Model)
{
    TMap<int32, FAction> ByTime;
    for (const McpAsp::FAtom& Atom : Model)
    {
        FAction A;
        if (Atom.Name == TEXT("move") && Atom.Args.Num() == 3)
        {
            A.To = Number(Atom.Args[0]);
            A.Kind = Atom.Args[1] == TEXT("walk") ? FAction::Walk : Atom.Args[1] == TEXT("jump") ? FAction::Jump : Atom.Args[1] == TEXT("step") ? FAction::Step : FAction::Bridge;
            ByTime.Add(Number(Atom.Args[2]), A);
        }
        else if (Atom.Name == TEXT("shove") && Atom.Args.Num() == 3)
        {
            A.Kind = FAction::Shove, A.Crate = Number(Atom.Args[0]);
            const int32 L = Location(Atom.Args[1]);
            A.bToPlate = L < 0, A.To = L < 0 ? -1 - L : L;
            ByTime.Add(Number(Atom.Args[2]), A);
        }
    }
    ByTime.KeySort(TLess<int32>());
    TArray<FAction> Steps;
    int32 Player = Spec.Start;
    TArray<int32> Crates;
    for (const FCrate& C : Spec.Crates) Crates.Add(C.Platform);
    for (TPair<int32, FAction>& Pair : ByTime)
    {
        FAction& A = Pair.Value;
        if (A.Kind == FAction::Shove)
        {
            const int32 L = Crates.IsValidIndex(A.Crate) ? Crates[A.Crate] : 0;
            A.bFromPlate = L < 0, A.From = L < 0 ? -1 - L : L;
            if (Crates.IsValidIndex(A.Crate)) Crates[A.Crate] = A.bToPlate ? -1 - A.To : A.To;
        }
        else
        {
            A.From = Player;
            A.Crate = A.Kind == FAction::Step ? Crates.IndexOfByKey(Player) : -1;
            for (int32 B = 0; B < Spec.Bridges.Num() && A.Kind == FAction::Bridge && A.Via < 0; ++B)
            {
                const FBridge& Br = Spec.Bridges[B];
                A.Via = (Br.A == A.From && Br.B == A.To) || (Br.A == A.To && Br.B == A.From) ? B : -1;
            }
            Player = A.To;
        }
        Steps.Add(A);
    }
    return Steps;
}
} // namespace

int32 Number(const FString& Text) { return FCString::Atoi(*Text); }

McpAsp::FResult Run(const FString& Text, const TArray<FString>& Assume, int32 Models, double Budget, const TArray<FString>& Options)
{
    McpAsp::FRequest Request;
    Request.Program = Text, Request.Assume = Assume, Request.MaxModels = Models, Request.BudgetSeconds = Budget, Request.Options = Options;
    return McpAsp::Solve(Request);
}

FShrunk Shrink(const FString& Text, TArray<FString> Core, const McpPhysicsLatent::FDeadline& Deadline, const TArray<FString>& Options)
{
    FShrunk Out;
    for (int32 I = Core.Num() - 1; I >= 0; --I)
    {
        if (Deadline.Passed())
        {
            Out.bMinimal = false;
            break;
        }
        TArray<FString> Without = Core;
        Without.RemoveAt(I);
        // the steps left share what is left of the deadline
        const McpAsp::FResult R = Run(Text, Without, 1, Deadline.Left() / (I + 1), Options);
        Out.Seconds += R.GroundSeconds + R.SolveSeconds;
        Core = R.Outcome == McpAsp::EOutcome::Unsat ? Without : Core;
        Out.bMinimal &= R.Outcome == McpAsp::EOutcome::Unsat || R.Outcome == McpAsp::EOutcome::Sat;
    }
    Out.Core = MoveTemp(Core);
    return Out;
}

bool Replay(const FSpec& Spec, const FMoves& M, const TArray<FAction>& Steps, FString& Why)
{
    const int32 N = M.N;
    FState S;
    S.Player = Spec.Start;
    for (const FCrate& C : Spec.Crates) S.Crate.Add(C.Platform);
    Drop(Spec, M, S);
    for (int32 K = 0; K < Steps.Num(); ++K)
    {
        const FAction& A = Steps[K];
        auto Fail = [&](const TCHAR* What) { Why = FString::Printf(TEXT("step %d (%s): %s"), K + 1, *Describe(Spec, A), What); return false; };
        if (A.Kind == FAction::Shove)
        {
            if (!S.Crate.IsValidIndex(A.Crate)) return Fail(TEXT("no such crate"));
            const int32 L = S.Crate[A.Crate], P = L >= 0 ? L : Spec.Plates[-1 - L].Platform;
            const int32 To = A.bToPlate ? -1 - A.To : A.To, ToP = A.bToPlate ? Spec.Plates[A.To].Platform : A.To;
            if (S.Player != P) return Fail(TEXT("the body is not beside the crate"));
            if (A.bToPlate && (ToP != P || Pressed(S, A.To))) return Fail(TEXT("that plate is elsewhere or taken"));
            if (!A.bToPlate && ToP != P && (!M.Push[P * N + ToP] || Blocked(Spec, M, S, P, ToP, 0))) return Fail(TEXT("the crate cannot be shoved there"));
            if (To == L) return Fail(TEXT("the crate is already there"));
            S.Crate[A.Crate] = To;
        }
        else
        {
            const int32 From = S.Player, To = A.To, I = From * N + To;
            if (From == To || Blocked(Spec, M, S, From, To, A.Kind == FAction::Jump ? 1 : A.Kind == FAction::Step ? 2 : 0)) return Fail(TEXT("a shut gate, a crate, a plate or a standing plank is in the way"));
            const bool bOk = A.Kind == FAction::Walk ? M.Walk[I]
                           : A.Kind == FAction::Jump ? M.Jump[I].Reach == EReach::All
                           : A.Kind == FAction::Step ? M.Step[I].Reach == EReach::All && M.Climb[From].Reach == EReach::All && S.Crate.Contains(From)
                                                     : Spec.Bridges.IsValidIndex(A.Via) && S.Dropped.Contains(A.Via) &&
                                                           ((Spec.Bridges[A.Via].A == From && Spec.Bridges[A.Via].B == To) || (Spec.Bridges[A.Via].A == To && Spec.Bridges[A.Via].B == From)) &&
                                                           BridgeOf(Spec, Spec.Bridges[A.Via].A, Spec.Bridges[A.Via].B, Spec.Bridges[A.Via].Length).bFits;
            if (!bOk) return Fail(TEXT("that move is not proven"));
            S.Player = To;
        }
        Drop(Spec, M, S);
    }
    Why = S.Player == Spec.Goal ? FString() : TEXT("the plan ends away from the goal");
    return Why.IsEmpty();
}

FPlan Solve(const FSpec& Spec, const FMoves& M, const McpPhysicsLatent::FDeadline& Deadline, bool bShrink)
{
    FPlan Out;
    if (Deadline.Passed())
    {
        Out.Verdict = FPlan::Timeout, Out.Fault = TEXT("the deadline passed before the plan was sought");
        return Out;
    }
    const FString Text = Program(Spec, M);
    TArray<FString> Assume{TEXT("want(goal)")};
    for (int32 G = 0; G < Spec.Gates.Num(); ++G)
    {
        Assume.Add(FString::Printf(TEXT("active(%d)"), G));
    }
    const McpAsp::FResult R = Run(Text, Assume, 0, Deadline.Left());
    Out.Seconds = R.GroundSeconds + R.SolveSeconds;
    if (R.Outcome == McpAsp::EOutcome::Error || R.Outcome == McpAsp::EOutcome::Timeout)
    {
        Out.Verdict = R.Outcome == McpAsp::EOutcome::Error ? FPlan::Error : FPlan::Timeout, Out.Fault = R.Error;
        return Out;
    }
    if (R.Outcome == McpAsp::EOutcome::Unsat)
    {
        Out.Verdict = FPlan::Unsolvable;
        const FShrunk Shrunk = bShrink ? Shrink(Text, R.Core, Deadline) : FShrunk{R.Core, false, 0.0};
        Out.Seconds += Shrunk.Seconds, Out.bMinimal = Shrunk.bMinimal;
        for (const FString& Atom : Shrunk.Core)
        {
            const int32 G = Atom.StartsWith(TEXT("active(")) ? Number(Atom.Mid(7)) : -1;
            Out.Conflict.Add(Spec.Gates.IsValidIndex(G) ? TEXT("gate:") + Spec.Gates[G].Name : TEXT("goal"));
        }
        Out.Reachable = ReachableFromStart(Spec, M);
        return Out;
    }
    Out.Verdict = FPlan::Solvable, Out.bOptimal = R.bOptimal && !R.bTimedOut;
    Out.Steps = SolvePlan(Spec, R.Models.Last());
    Out.bReplayed = Replay(Spec, M, Out.Steps, Out.ReplayWhy);
    return Out;
}
} // namespace McpPuzzle
