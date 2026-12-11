// Copyright (c) 2025 EngineWire Contributors
//
// The generator (McpPuzzle.h). clingo places the elements under the named rules (McpPuzzleProgram.cpp): the puzzle is
// solvable, its goal is out of reach without them, and some plan uses every one. The rules see one plan, not the
// shortest, so each placement is then planned for real (Solve) and kept only when its shortest plan, replayed, still
// shoves every crate, presses every plate, passes every gate and crosses every bridge; otherwise the placement is cut
// off by a constraint and the search goes on (counterexample-guided, up to MaxRounds placements).

#include "Puzzle/McpPuzzle.h"
#include "Puzzle/McpPuzzleAsp.h"

namespace McpPuzzle
{
namespace
{
constexpr int32 MaxRounds = 24;

void PlaceChosen(FSpec& Spec, const FAsk& Ask, const TArray<McpAsp::FAtom>& Model)
{
    Spec.Crates.SetNum(Ask.Crates), Spec.Plates.SetNum(Ask.Plates), Spec.Gates.SetNum(Ask.Gates), Spec.Bridges.SetNum(Ask.Bridges);
    for (const McpAsp::FAtom& Atom : Model)
    {
        TArray<int32> V;
        for (const FString& Arg : Atom.Args) V.Add(Number(Arg));
        if (Atom.Name == TEXT("cstart") && Spec.Crates.IsValidIndex(V[0])) Spec.Crates[V[0]].Platform = V[1];
        else if (Atom.Name == TEXT("on") && Spec.Plates.IsValidIndex(V[0])) Spec.Plates[V[0]].Platform = V[1];
        else if (Atom.Name == TEXT("gside") && Spec.Gates.IsValidIndex(V[0])) Spec.Gates[V[0]].A = V[1], Spec.Gates[V[0]].B = V[2];
        else if (Atom.Name == TEXT("gplate") && Spec.Gates.IsValidIndex(V[0])) Spec.Gates[V[0]].Plates.Add(V[1]);
        else if (Atom.Name == TEXT("bside") && Spec.Bridges.IsValidIndex(V[0])) Spec.Bridges[V[0]].A = V[1], Spec.Bridges[V[0]].B = V[2];
        else if (Atom.Name == TEXT("bplate") && Spec.Bridges.IsValidIndex(V[0])) Spec.Bridges[V[0]].Plate = V[1];
    }
    auto Name = [](const TCHAR* Kind, int32 I) { return FString::Printf(TEXT("%s%d"), Kind, I + 1); };
    for (int32 I = 0; I < Spec.Crates.Num(); ++I) Spec.Crates[I].Name = Name(TEXT("Crate"), I);
    for (int32 I = 0; I < Spec.Plates.Num(); ++I) Spec.Plates[I].Name = Name(TEXT("Plate"), I);
    for (int32 I = 0; I < Spec.Gates.Num(); ++I) Spec.Gates[I].Name = Name(TEXT("Gate"), I);
    for (int32 I = 0; I < Spec.Bridges.Num(); ++I) Spec.Bridges[I].Name = Name(TEXT("Bridge"), I);
}

/** The placement (not the plan the model shows with it) as one constraint that rules it out. */
FString Cut(const TArray<McpAsp::FAtom>& Model)
{
    FString Body;
    static const TSet<FString> Placed = {TEXT("cstart"), TEXT("on"), TEXT("gside"), TEXT("gplate"), TEXT("bside"), TEXT("bplate")};
    for (const McpAsp::FAtom& Atom : Model)
    {
        if (!Placed.Contains(Atom.Name)) continue;
        Body += (Body.IsEmpty() ? TEXT("") : TEXT(", ")) + Atom.Name + TEXT("(") + FString::Join(Atom.Args, TEXT(",")) + TEXT(")");
    }
    return TEXT(":- ") + Body + TEXT(".\n");
}

/** The first element the shortest plan does without, empty when it needs them all. */
FString Unneeded(const FSpec& Spec, const FMoves& M, const FPlan& Plan)
{
    auto Any = [&Plan](TFunctionRef<bool(const FAction&)> Uses) { return Plan.Steps.ContainsByPredicate(Uses); };
    for (int32 C = 0; C < Spec.Crates.Num(); ++C)
    {
        if (!Any([C](const FAction& A) { return A.Kind == FAction::Shove && A.Crate == C; })) return Spec.Crates[C].Name;
    }
    for (int32 Q = 0; Q < Spec.Plates.Num(); ++Q)
    {
        if (!Any([Q](const FAction& A) { return A.Kind == FAction::Shove && A.bToPlate && A.To == Q; })) return Spec.Plates[Q].Name;
    }
    for (const FGate& G : Spec.Gates)
    {
        const bool bPassed = Any([&](const FAction& A) {
            const bool bPair = (A.From == G.A && A.To == G.B) || (A.From == G.B && A.To == G.A);
            return A.Kind != FAction::Shove && (bPair || ((A.Kind == FAction::Jump || A.Kind == FAction::Step) && Crosses(Spec, M, A.From, A.To, A.Kind == FAction::Step, G.A, G.B)));
        });
        if (!bPassed) return G.Name;
    }
    for (int32 R = 0; R < Spec.Bridges.Num(); ++R)
    {
        if (!Any([R](const FAction& A) { return A.Kind == FAction::Bridge && A.Via == R; })) return Spec.Bridges[R].Name;
    }
    return FString();
}
} // namespace

FGenerated Generate(FSpec& Spec, const FMoves& M, const FAsk& Ask)
{
    FGenerated Out;
    const FString Text = GenerateProgram(Spec, M, Ask);
    TArray<FString> Assume;
    for (const FString& Name : GenerateRules())
    {
        Assume.Add(FString::Printf(TEXT("rule(%s)"), *Name));
    }
    const TArray<FString> Options = {FString::Printf(TEXT("--seed=%d"), Ask.Seed), TEXT("--rand-freq=0.2"), TEXT("--sign-def=rnd")};
    FString Cuts;
    for (Out.Rounds = 1; Out.Rounds <= MaxRounds; ++Out.Rounds)
    {
        const McpAsp::FResult R = Run(Text + Cuts, Assume, 1, Spec.BudgetSeconds, Options);
        if (R.Outcome != McpAsp::EOutcome::Sat)
        {
            const bool bFirst = Out.Rounds == 1, bUnsat = R.Outcome == McpAsp::EOutcome::Unsat;
            Out.Error = bUnsat ? (bFirst ? TEXT("no placement satisfies every rule") : TEXT("every placement left has a shortest plan that does without an element"))
                        : R.Outcome == McpAsp::EOutcome::Timeout ? TEXT("the search ran out of time") : R.Error;
            for (const FString& Atom : bUnsat && bFirst ? Shrink(Text, R.Core, Spec.BudgetSeconds, Options) : TArray<FString>())
            {
                Out.Conflict.Add(Atom.Mid(5).LeftChop(1));
            }
            return Out;
        }
        FSpec Trial = Spec;
        PlaceChosen(Trial, Ask, R.Models[0]);
        const FPlan Plan = Solve(Trial, M);
        const FString Spare = Plan.Verdict == FPlan::Solvable && Plan.bReplayed ? Unneeded(Trial, M, Plan) : FString(TEXT("the plan"));
        if (Spare.IsEmpty())
        {
            Spec = MoveTemp(Trial);
            Out.bOk = true;
            return Out;
        }
        Cuts += Cut(R.Models[0]);
    }
    Out.Rounds = MaxRounds;
    Out.Error = FString::Printf(TEXT("none of %d placements had a shortest plan that needs every element"), MaxRounds);
    return Out;
}
} // namespace McpPuzzle
