// Copyright (c) 2025 EngineWire Contributors
//
// The puzzle as an answer set program (McpPuzzlePlan.h). Platforms are numbers; a crate stands on a platform (pl(P),
// off its plates, where it serves as a step at whichever edge the body pushes it to) or on a plate (pt(Q)). At each
// time step the body makes one move along a proven link, or shoves a crate it stands beside: between a platform's free
// spot and its plates, or over a shared edge onto a level or lower platform. A plate is pressed while a crate is on it;
// a gate shuts its pair of platforms while any of its plates is up; a bridge drops for good once its plate is pressed.
// A jump is shut while a shut gate's wall, a crate where it runs, takes off, flies too low or lands, or a plank still
// standing is in its way, and never made where a plate lies under its takeoff or landing (McpPuzzleZones.cpp). A gate's
// wall comes near no platform but its own pair (WallMeets), so of the walks and shoves it shuts only its pair's.
// The actions follow one another from the start with no idle step between (an idle step changes nothing, so every plan
// has a gapless twin, and without the gaps proving a plan shortest does not try every way of spacing it out).
// Solving minimises the actions, so the plan is a shortest one (and of those, one with the fewest jumps); with the goal
// and each gate as assumptions, an unsatisfiable answer names the ones that cannot all hold. The generator chooses where
// the elements go under named rules, each a constraint guarded by rule(Name), so a request nothing satisfies names the
// rules in conflict; what stands in a jump's way is known to it for every place it may put a plate or a crate.

#include "Puzzle/McpPuzzlePlan.h"

namespace McpPuzzle
{
namespace
{
const TCHAR* const PlanAsp = TEXT(R"ASP(
#defined jcrate/4. #defined scrate/4. #defined jpad/2. #defined spad/2. #defined jplank/3. #defined splank/3.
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
jshut(A,B,T) :- jcrate(A,B,C,L), at(C,L,T).  sshut(A,B,T) :- scrate(A,B,C,L), at(C,L,T).
jshut(A,B,T) :- jplank(A,B,R), time(T), not down(R,T).  sshut(A,B,T) :- splank(A,B,R), time(T), not down(R,T).
go(A,B,jump,T) :- jump(A,B), time(T), not blocked(A,B,T), not jshut(A,B,T), not jpad(A,B).
go(A,B,step,T) :- sjump(A,B), climb(A), standing(A,T), not blocked(A,B,T), not sshut(A,B,T), not spad(A,B).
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
:- acted(T), T > 0, not acted(T-1).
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

/** What of the given elements stands in each proven jump's way: crates by where they may stand, plates, planks. */
void InWayFacts(FString& Out, const FSpec& Spec, const FMoves& M)
{
    for (int32 I = 0; I < M.N * M.N; ++I)
    {
        const int32 A = I / M.N, B = I % M.N;
        for (const bool bStep : {false, true})
        {
            if (A == B || (bStep ? M.Step[I] : M.Jump[I]).Reach != EReach::All)
            {
                continue;
            }
            const TCHAR* Kind = bStep ? TEXT("s") : TEXT("j");
            for (int32 C = 0; C < Spec.Crates.Num(); ++C)
            {
                for (const int32 P : {A, B})
                {
                    Out += CrateBlocks(Spec, M, A, B, bStep, C, P) ? FString::Printf(TEXT("%screate(%d,%d,%d,pl(%d)).\n"), Kind, A, B, C, P) : FString();
                }
                for (int32 Q = 0; Q < Spec.Plates.Num(); ++Q)
                {
                    Out += CrateBlocks(Spec, M, A, B, bStep, C, -1 - Q) ? FString::Printf(TEXT("%screate(%d,%d,%d,pt(%d)).\n"), Kind, A, B, C, Q) : FString();
                }
            }
            Out += PadBlocks(Spec, M, A, B, bStep) ? FString::Printf(TEXT("%spad(%d,%d).\n"), Kind, A, B) : FString();
            for (int32 R = 0; R < Spec.Bridges.Num(); ++R)
            {
                const FBridge& Br = Spec.Bridges[R];
                const FBridgeFit Fit = BridgeOf(Spec, Br.A, Br.B, Br.Length);
                Out += Fit.bFits && PlankInWay(Spec, M, A, B, bStep, Br.A, Br.B, Fit.Length) ? FString::Printf(TEXT("%splank(%d,%d,%d).\n"), Kind, A, B, R) : FString();
            }
        }
    }
}
} // namespace

FString GroundFacts(const FSpec& Spec, const FMoves& M)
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

FString PlanRules() { return PlanAsp; }

void PlankWallFacts(FString& Out, const FSpec& Spec, const FMoves& M, int32 A, int32 B, double Length)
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

FString Program(const FSpec& Spec, const FMoves& M)
{
    FString Out = GroundFacts(Spec, M);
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
            PlankWallFacts(Out, Spec, M, Spec.Bridges[R].A, Spec.Bridges[R].B, Spec.Bridges[R].Length);
        }
    }
    InWayFacts(Out, Spec, M);
    return Out + PlanAsp + AuditAsp;
}
} // namespace McpPuzzle
