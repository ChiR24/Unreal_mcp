// Copyright (c) 2025 EngineWire Contributors
//
// The generator (McpPuzzlePlan.h). clingo places the elements under the named rules: the puzzle is solvable, its goal
// is out of reach without them, and some plan uses every one. The rules see one plan, not the shortest, so each
// placement is then planned for real (Solve) and kept only when its plan is proven shortest, replays, and shoves every
// crate, presses every plate, passes every gate and crosses every bridge; otherwise the placement is cut off by a
// constraint, the reason kept, and the search goes on (counterexample-guided, up to MaxRounds placements), every call
// under the request's one deadline. A gate stands only between platforms that face each other across an edge or a gap,
// and whose wall comes near no other platform (WallMeets), as a given gate must.
// What stands in a jump's way depends on where the plates and crates go, so the program is told, for each count of
// plates a platform may hold, which spots on it would be in each jump's way.

#include "Puzzle/McpPuzzlePlan.h"


namespace McpPuzzle
{
namespace
{
constexpr int32 MaxRounds = 24;

// The generator's choices and rules. A gate and a bridge each take one plate, and each plate drives one of them.
const TCHAR* const MakeAsp = TEXT(R"ASP(
#defined jcratepl/5. #defined scratepl/5. #defined jcratept/5. #defined scratept/5.
#defined jpadat/5. #defined spadat/5. #defined jplankat/4. #defined splankat/4.
active(G) :- gate(G).
1 { cstart(C,P) : platform(P) } 1 :- crate(C).
1 { on(Q,P) : platform(P), slots(P,K), K >= 2 } 1 :- plate(Q).
1 { gside(G,A,B) : gateable(A,B) } 1 :- gate(G).
1 { gplate(G,Q) : plate(Q) } 1 :- gate(G).
1 { bside(R,A,B) : bridgeable(A,B) } 1 :- bridge(R).
1 { bplate(R,Q) : plate(Q) } 1 :- bridge(R).
pcount(P,N) :- platform(P), N = #count{ Q : on(Q,P) }.
pslot(Q,K+1) :- on(Q,P), K = #count{ Q2 : on(Q2,P), Q2 < Q }.
jcrate(A,B,C,pl(P)) :- jcratepl(A,B,C,P,N), pcount(P,N).  scrate(A,B,C,pl(P)) :- scratepl(A,B,C,P,N), pcount(P,N).
jcrate(A,B,C,pt(Q)) :- jcratept(A,B,P,N,K), on(Q,P), pcount(P,N), pslot(Q,K), crate(C).
scrate(A,B,C,pt(Q)) :- scratept(A,B,P,N,K), on(Q,P), pcount(P,N), pslot(Q,K), crate(C).
jpad(A,B) :- jpadat(A,B,P,N,K), on(Q,P), pcount(P,N), pslot(Q,K).  spad(A,B) :- spadat(A,B,P,N,K), on(Q,P), pcount(P,N), pslot(Q,K).
jplank(A,B,R) :- jplankat(A,B,BA,BB), bside(R,BA,BB).  splank(A,B,R) :- splankat(A,B,BA,BB), bside(R,BA,BB).
:- rule(solvable), not done.
gated(A,B) :- gside(_,A,B).  gated(A,B) :- gside(_,B,A).
triv(P) :- start(P).
triv(B) :- triv(A), walk(A,B), not gated(A,B).
jgated(A,B) :- jcross(A,B,GA,GB), gated(GA,GB).
triv(B) :- triv(A), jump(A,B), not gated(A,B), not jgated(A,B).
:- rule(needs_elements), goal(P), triv(P).
pressedever(Q) :- pressed(Q,_).
:- rule(every_plate_used), plate(Q), not pressedever(Q).
crossed(G) :- gside(G,A,B), player(A,T), move(B,_,T).
crossed(G) :- gside(G,A,B), player(B,T), move(A,_,T).
:- rule(every_gate_passed), gate(G), not crossed(G).
bcrossed(R) :- bside(R,A,B), player(A,T), move(B,bridge,T).
bcrossed(R) :- bside(R,A,B), player(B,T), move(A,bridge,T).
:- rule(every_bridge_crossed), bridge(R), not bcrossed(R).
:- rule(every_crate_moved), crate(C), not shoved(C,_).
:- rule(plates_fit), platform(P), slots(P,K), #count{ Q : on(Q,P) } >= K.
:- rule(plates_wired), plate(Q), #count{ g,G : gplate(G,Q) ; b,R : bplate(R,Q) } != 1.
:- rule(one_gate_per_pair), gside(G1,A,B), gside(G2,A,B), G1 < G2.
{ rule(R) } :- name(R).
#show cstart/2. #show on/2. #show gside/3. #show gplate/2. #show bside/3. #show bplate/2.
)ASP");

/** For every proven jump with P as one of its platforms, and every count of plates P may hold: the crates on P's free
 *  spot (or the edges they are stepped from), the crates on its plates and the plates' pads in that jump's way; and the
 *  planks of the bridges that may be placed. */
void GenerateInWay(FString& Out, const FSpec& Spec, const FMoves& M, const FAsk& Ask, const TArray<TPair<int32, int32>>& Bridgeable)
{
    FSpec Trial = Spec;
    Trial.Crates.SetNum(Ask.Crates);
    for (int32 I = 0; I < M.N * M.N; ++I)
    {
        const int32 A = I / M.N, B = I % M.N;
        for (const bool bStep : {false, true})
        {
            const TCHAR* Kind = bStep ? TEXT("s") : TEXT("j");
            if (A == B || (bStep ? M.Step[I] : M.Jump[I]).Reach != EReach::All)
            {
                continue;
            }
            for (const int32 P : {A, B})
            {
                for (int32 Held = 0; Held < FMath::Max(1, M.Slots[P]); ++Held)
                {
                    Trial.Plates.Init(FPlate{FString(), P}, Held);
                    for (int32 C = 0; C < Ask.Crates; ++C)
                    {
                        Out += CrateBlocks(Trial, M, A, B, bStep, C, P) ? FString::Printf(TEXT("%scratepl(%d,%d,%d,%d,%d).\n"), Kind, A, B, C, P, Held) : FString();
                    }
                    for (int32 K = 1; K <= Held; ++K)
                    {
                        Out += CrateBlocks(Trial, M, A, B, bStep, 0, -K) ? FString::Printf(TEXT("%scratept(%d,%d,%d,%d,%d).\n"), Kind, A, B, P, Held, K) : FString();
                        const FVector Pad = SlotPoint(Trial, P, K) + FVector(0.0, 0.0, PlateCm);
                        Out += PadInWay(Trial, M, A, B, bStep, Pad) ? FString::Printf(TEXT("%spadat(%d,%d,%d,%d,%d).\n"), Kind, A, B, P, Held, K) : FString();
                    }
                }
            }
            for (const TPair<int32, int32>& Pair : Bridgeable)
            {
                const double Length = BridgeOf(Spec, Pair.Key, Pair.Value, 0.0).Length;
                Out += PlankInWay(Spec, M, A, B, bStep, Pair.Key, Pair.Value, Length) ? FString::Printf(TEXT("%splankat(%d,%d,%d,%d).\n"), Kind, A, B, Pair.Key, Pair.Value) : FString();
            }
        }
    }
}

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

/** The first element the shortest plan does without, empty when it uses them all. */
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

const TArray<FString>& GenerateRules()
{
    static const TArray<FString> Names = {TEXT("solvable"), TEXT("needs_elements"), TEXT("every_plate_used"), TEXT("every_gate_passed"), TEXT("every_bridge_crossed"),
                                          TEXT("every_crate_moved"), TEXT("plates_fit"), TEXT("plates_wired"), TEXT("one_gate_per_pair")};
    return Names;
}

FString GenerateProgram(const FSpec& Spec, const FMoves& M, const FAsk& Ask)
{
    FString Out = GroundFacts(Spec, M);
    const int32 N = M.N;
    TArray<TPair<int32, int32>> Bridgeable;
    for (int32 A = 0; A < N; ++A)
    {
        for (int32 B = A + 1; B < N; ++B)
        {
            const bool bLinked = M.Walk[A * N + B] || M.Walk[B * N + A] || M.Jump[A * N + B].Reach == EReach::All || M.Jump[B * N + A].Reach == EReach::All;
            if (bLinked && M.G(A, B).Dist >= 0.0 && M.G(A, B).Facing > 0.0 && WallMeets(Spec, A, B) < 0)
            {
                Out += FString::Printf(TEXT("gateable(%d,%d).\n"), A, B);
            }
            else if (!bLinked && BridgeOf(Spec, A, B, 0.0).bFits)
            {
                Out += FString::Printf(TEXT("bridgeable(%d,%d).\n"), A, B);
                PlankWallFacts(Out, Spec, M, A, B, 0.0);
                Bridgeable.Add(TPair<int32, int32>(A, B));
            }
        }
    }
    auto Count = [&Out](const TCHAR* Name, int32 K) { Out += K > 0 ? FString::Printf(TEXT("%s(0..%d).\n"), Name, K - 1) : FString(); };
    Count(TEXT("crate"), Ask.Crates), Count(TEXT("plate"), Ask.Plates), Count(TEXT("gate"), Ask.Gates), Count(TEXT("bridge"), Ask.Bridges);
    for (const FString& Name : GenerateRules())
    {
        Out += FString::Printf(TEXT("name(%s).\n"), *Name);
    }
    GenerateInWay(Out, Spec, M, Ask, Bridgeable);
    return Out + PlanRules() + MakeAsp;
}

FGenerated Generate(FSpec& Spec, const FMoves& M, const FAsk& Ask, const McpPhysicsLatent::FDeadline& Deadline)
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
    McpAsp::FResult Late;
    Late.Outcome = McpAsp::EOutcome::Timeout;
    for (Out.Rounds = 1; Out.Rounds <= MaxRounds; ++Out.Rounds)
    {
        const McpAsp::FResult R = Deadline.Passed() ? Late : Run(Text + Cuts, Assume, 1, Deadline.Left(), Options);
        Out.Seconds += R.GroundSeconds + R.SolveSeconds;
        if (R.Outcome != McpAsp::EOutcome::Sat)
        {
            const bool bFirst = Out.Rounds == 1, bUnsat = R.Outcome == McpAsp::EOutcome::Unsat;
            Out.Outcome = !bUnsat ? (R.Outcome == McpAsp::EOutcome::Timeout ? FGenerated::Timeout : FGenerated::Error) : bFirst ? FGenerated::Unplaceable : FGenerated::Exhausted;
            Out.Why = Out.Outcome == FGenerated::Timeout ? FString::Printf(TEXT("the deadline passed while placement %d was sought"), Out.Rounds)
                      : Out.Outcome == FGenerated::Error ? R.Error
                      : !bFirst ? FString::Printf(TEXT("no placement is left after %d dropped"), Out.Rounds - 1)
                      : R.Core.Num() > 0
                          ? FString(TEXT("no placement satisfies every rule"))
                          // unsatisfiable with no rule assumed: the counts themselves have no place on these platforms
                          : FString(TEXT("these counts cannot be placed on these platforms under any rules: each gate needs a plate and two linked platforms facing "
                                         "each other whose wall comes near no other platform, each bridge a plate and two platforms out of each other's reach that a "
                                         "plank spans, each plate a top with room for it"));
            const FShrunk Shrunk = bUnsat && bFirst ? Shrink(Text, R.Core, Deadline, Options) : FShrunk{{}, false, 0.0};
            Out.Seconds += Shrunk.Seconds, Out.bMinimal = Shrunk.bMinimal;
            for (const FString& Atom : Shrunk.Core)
            {
                Out.Conflict.Add(Atom.Mid(5).LeftChop(1));
            }
            return Out;
        }
        FSpec Trial = Spec;
        PlaceChosen(Trial, Ask, R.Models[0]);
        const FPlan Plan = Solve(Trial, M, Deadline, false);
        Out.Seconds += Plan.Seconds;
        if (Plan.Verdict == FPlan::Timeout || Plan.Verdict == FPlan::Error || (Plan.Verdict == FPlan::Solvable && !Plan.bOptimal))
        {
            Out.Outcome = Plan.Verdict == FPlan::Error ? FGenerated::Error : FGenerated::Timeout;
            Out.Why = Plan.Verdict == FPlan::Error ? Plan.Fault : FString::Printf(TEXT("the deadline passed before placement %d's plan was proven shortest"), Out.Rounds);
            return Out;
        }
        const FString Spare = Plan.Verdict == FPlan::Solvable && Plan.bReplayed ? Unneeded(Trial, M, Plan) : FString();
        const FString Reason = Plan.Verdict == FPlan::Unsolvable ? FString(TEXT("no plan within the horizon"))
                               : !Plan.bReplayed               ? TEXT("its plan failed the replay: ") + Plan.ReplayWhy
                               : !Spare.IsEmpty()              ? TEXT("its shortest plan does without ") + Spare
                                                               : FString();
        if (Reason.IsEmpty())
        {
            Spec = MoveTemp(Trial);
            Out.Outcome = FGenerated::Placed, Out.Plan = Plan;
            return Out;
        }
        Out.Rejected.Add(FString::Printf(TEXT("placement %d: %s"), Out.Rounds, *Reason));
        Cuts += Cut(R.Models[0]);
    }
    Out.Rounds = MaxRounds, Out.Outcome = FGenerated::Exhausted;
    Out.Why = FString::Printf(TEXT("none of %d placements had a proven-shortest plan that uses every element"), MaxRounds);
    return Out;
}
} // namespace McpPuzzle
