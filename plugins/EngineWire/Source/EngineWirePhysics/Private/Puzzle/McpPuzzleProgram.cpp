// Copyright (c) 2025 EngineWire Contributors
//
// The puzzle as an answer set program (McpPuzzle.h). Platforms are numbers; a crate stands on a platform (pl(P), off
// its plates, where it serves as a step at whichever edge the body pushes it to) or on a plate (pt(Q)). At each time
// step the body makes one move along a proven link, or shoves a crate it stands beside: between a platform's free spot
// and its plates, or over a shared edge onto a level or lower platform. A plate is pressed while a crate is on it; a
// gate shuts its pair of platforms while any of its plates is up; a bridge drops for good once its plate is pressed.
// Solving minimises the actions, so the plan is a shortest one (and of those, one with the fewest jumps); with the goal
// and each gate as assumptions, an unsatisfiable answer names the ones that cannot all hold. The generator chooses where
// the elements go under named rules, each a constraint guarded by rule(Name), so a request nothing satisfies names the
// rules in conflict.

#include "Puzzle/McpPuzzle.h"

namespace McpPuzzle
{
namespace
{
const TCHAR* const PlanAsp = TEXT(R"ASP(
time(0..h). step(T) :- time(T), T < h.
base(pl(P),P) :- platform(P).  base(pt(Q),P) :- on(Q,P).
player(P,0) :- start(P).
at(C,pl(P),0) :- cstart(C,P).
pressed(Q,T) :- at(_,pt(Q),T).
shut(G,T) :- gate(G), active(G), time(T), gplate(G,Q), not pressed(Q,T).
blocked(A,B,T) :- gside(G,A,B), shut(G,T).  blocked(B,A,T) :- gside(G,A,B), shut(G,T).
bstuck(R) :- bside(R,A,B), gside(_,GA,GB), bblock(A,B,GA,GB).  bstuck(R) :- bside(R,A,B), gside(_,GB,GA), bblock(A,B,GA,GB).
down(R,T) :- bplate(R,Q), pressed(Q,T0), time(T), T0 <= T, not bstuck(R).
standing(P,T) :- at(_,pl(P),T).
go(A,B,walk,T) :- walk(A,B), time(T), not blocked(A,B,T).
jshut(A,B,T) :- jcross(A,B,GA,GB), gside(G,GA,GB), shut(G,T).  jshut(A,B,T) :- jcross(A,B,GA,GB), gside(G,GB,GA), shut(G,T).
sshut(A,B,T) :- scross(A,B,GA,GB), gside(G,GA,GB), shut(G,T).  sshut(A,B,T) :- scross(A,B,GA,GB), gside(G,GB,GA), shut(G,T).
go(A,B,jump,T) :- jump(A,B), time(T), not blocked(A,B,T), not jshut(A,B,T).
go(A,B,step,T) :- sjump(A,B), climb(A), standing(A,T), not blocked(A,B,T), not sshut(A,B,T).
go(A,B,bridge,T) :- bside(R,A,B), down(R,T), not blocked(A,B,T).
go(B,A,bridge,T) :- bside(R,A,B), down(R,T), not blocked(B,A,T).
taken(Q,T) :- at(_,pt(Q),T).
shovable(C,pt(Q),T) :- at(C,L,T), base(L,P), player(P,T), on(Q,P), L != pt(Q), not taken(Q,T).
shovable(C,pl(P),T) :- at(C,pt(Q),T), on(Q,P), player(P,T).
shovable(C,pl(B),T) :- at(C,L,T), base(L,P), player(P,T), push(P,B), not blocked(P,B,T).
{ move(B,K,T) : go(A,B,K,T), player(A,T) ; shove(C,L,T) : shovable(C,L,T) } 1 :- step(T).
moved(T) :- move(_,_,T).
player(B,T+1) :- move(B,_,T).
player(P,T+1) :- player(P,T), step(T), not moved(T).
at(C,L,T+1) :- shove(C,L,T).
shoved(C,T) :- shove(C,_,T).
at(C,L,T+1) :- at(C,L,T), step(T), not shoved(C,T).
acted(T) :- moved(T).  acted(T) :- shoved(_,T).
reached(T) :- player(P,T), goal(P).
done :- reached(T).
:- acted(T), reached(T0), T0 <= T.
#show move/3. #show shove/3.
)ASP");

const TCHAR* const AuditAsp = TEXT(R"ASP(
{ active(G) } :- gate(G).
{ want(goal) }.
:- want(goal), not done.
#minimize { 1@2,T : acted(T) }.
#minimize { 1@1,T : move(_,jump,T) ; 1@1,T : move(_,step,T) }.
)ASP");

// The generator's choices and rules. A gate and a bridge each take one plate, and each plate drives one of them.
const TCHAR* const MakeAsp = TEXT(R"ASP(
active(G) :- gate(G).
1 { cstart(C,P) : platform(P) } 1 :- crate(C).
1 { on(Q,P) : platform(P), slots(P,K), K >= 2 } 1 :- plate(Q).
1 { gside(G,A,B) : gateable(A,B) } 1 :- gate(G).
1 { gplate(G,Q) : plate(Q) } 1 :- gate(G).
1 { bside(R,A,B) : bridgeable(A,B) } 1 :- bridge(R).
1 { bplate(R,Q) : plate(Q) } 1 :- bridge(R).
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

void Fact(FString& Out, const TCHAR* Name, std::initializer_list<int32> Args)
{
    Out += Name;
    Out += TEXT("(");
    int32 I = 0;
    for (const int32 A : Args)
    {
        Out += (I++ > 0 ? TEXT(",") : TEXT("")) + FString::FromInt(A);
    }
    Out += TEXT(").\n");
}

/** The gate walls (of any pair a gate may stand between) in the way of a bridge plank falling from A to B. */
void PlankFacts(FString& Out, const FSpec& Spec, const FMoves& M, int32 A, int32 B, double Length)
{
    const FBridgeFit Fit = BridgeOf(Spec, A, B, Length);
    for (int32 GA = 0; GA < M.N; ++GA)
    {
        for (int32 GB = GA + 1; GB < M.N; ++GB)
        {
            if (Fit.bFits && PlankMeetsWall(Spec, M, A, B, M.G(A, B).Dist + Fit.Overlap.Hi, GA, GB)) Fact(Out, TEXT("bblock"), {A, B, GA, GB});
        }
    }
}

/** The platforms and every proven move, shared by the audit and the generator. */
FString Ground(const FSpec& Spec, const FMoves& M)
{
    const int32 N = M.N;
    FString Out = FString::Printf(TEXT("#const h=%d.\nplatform(0..%d).\nstart(%d). goal(%d).\n"), Spec.Horizon, N - 1, Spec.Start, Spec.Goal);
    for (int32 P = 0; P < N; ++P)
    {
        Fact(Out, TEXT("slots"), {P, M.Slots[P]});
        if (M.Climb[P].Reach == EReach::All)
        {
            Fact(Out, TEXT("climb"), {P});
        }
        for (int32 B = 0; B < N; ++B)
        {
            const int32 I = P * N + B;
            if (P == B)
            {
                continue;
            }
            if (M.Walk[I]) Fact(Out, TEXT("walk"), {P, B});
            if (M.Jump[I].Reach == EReach::All) Fact(Out, TEXT("jump"), {P, B});
            if (M.Step[I].Reach == EReach::All) Fact(Out, TEXT("sjump"), {P, B});
            if (M.Push[I]) Fact(Out, TEXT("push"), {P, B});
            // the gate walls (of any pair a gate may stand between) each jump passes through
            for (int32 GA = 0; GA < N; ++GA)
            {
                for (int32 GB = GA + 1; GB < N; ++GB)
                {
                    if (Crosses(Spec, M, P, B, false, GA, GB)) Fact(Out, TEXT("jcross"), {P, B, GA, GB});
                    if (Crosses(Spec, M, P, B, true, GA, GB)) Fact(Out, TEXT("scross"), {P, B, GA, GB});
                }
            }
        }
    }
    return Out;
}
} // namespace

const TArray<FString>& GenerateRules()
{
    static const TArray<FString> Names = {TEXT("solvable"), TEXT("needs_elements"), TEXT("every_plate_used"), TEXT("every_gate_passed"), TEXT("every_bridge_crossed"),
                                          TEXT("every_crate_moved"), TEXT("plates_fit"), TEXT("plates_wired"), TEXT("one_gate_per_pair")};
    return Names;
}

FString Program(const FSpec& Spec, const FMoves& M)
{
    FString Out = Ground(Spec, M);
    for (int32 C = 0; C < Spec.Crates.Num(); ++C)
    {
        Fact(Out, TEXT("cstart"), {C, Spec.Crates[C].Platform});
    }
    for (int32 Q = 0; Q < Spec.Plates.Num(); ++Q)
    {
        Fact(Out, TEXT("plate"), {Q});
        Fact(Out, TEXT("on"), {Q, Spec.Plates[Q].Platform});
    }
    for (int32 G = 0; G < Spec.Gates.Num(); ++G)
    {
        Fact(Out, TEXT("gate"), {G});
        Fact(Out, TEXT("gside"), {G, Spec.Gates[G].A, Spec.Gates[G].B});
        for (const int32 Q : Spec.Gates[G].Plates)
        {
            Fact(Out, TEXT("gplate"), {G, Q});
        }
    }
    for (int32 R = 0; R < Spec.Bridges.Num(); ++R)
    {
        // a bridge that does not provably come to rest walkable is no link
        if (BridgeOf(Spec, Spec.Bridges[R].A, Spec.Bridges[R].B, Spec.Bridges[R].Length).bFits)
        {
            Fact(Out, TEXT("bside"), {R, Spec.Bridges[R].A, Spec.Bridges[R].B});
            Fact(Out, TEXT("bplate"), {R, Spec.Bridges[R].Plate});
            PlankFacts(Out, Spec, M, Spec.Bridges[R].A, Spec.Bridges[R].B, Spec.Bridges[R].Length);
        }
    }
    return Out + PlanAsp + AuditAsp;
}

FString GenerateProgram(const FSpec& Spec, const FMoves& M, const FAsk& Ask)
{
    FString Out = Ground(Spec, M);
    const int32 N = M.N;
    for (int32 A = 0; A < N; ++A)
    {
        for (int32 B = A + 1; B < N; ++B)
        {
            const bool bLinked = M.Walk[A * N + B] || M.Walk[B * N + A] || M.Jump[A * N + B].Reach == EReach::All || M.Jump[B * N + A].Reach == EReach::All;
            if (bLinked)
            {
                Fact(Out, TEXT("gateable"), {A, B});
            }
            else if (BridgeOf(Spec, A, B, 0.0).bFits)
            {
                Fact(Out, TEXT("bridgeable"), {A, B});
                PlankFacts(Out, Spec, M, A, B, 0.0);
            }
        }
    }
    auto Count = [&Out](const TCHAR* Name, int32 K) { Out += K > 0 ? FString::Printf(TEXT("%s(0..%d).\n"), Name, K - 1) : FString(); };
    Count(TEXT("crate"), Ask.Crates), Count(TEXT("plate"), Ask.Plates), Count(TEXT("gate"), Ask.Gates), Count(TEXT("bridge"), Ask.Bridges);
    for (const FString& Name : GenerateRules())
    {
        Out += FString::Printf(TEXT("name(%s).\n"), *Name);
    }
    return Out + PlanAsp + MakeAsp;
}
} // namespace McpPuzzle
