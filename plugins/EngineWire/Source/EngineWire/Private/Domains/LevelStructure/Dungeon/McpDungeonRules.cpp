// Copyright (c) 2025 EngineWire Contributors
//
// generate_dungeon's rules (McpDungeon.h): the answer set program and the counting lint.

#include "Domains/LevelStructure/Dungeon/McpDungeon.h"

namespace McpDungeon
{
namespace
{
// A w x h grid whose border is wall. Phase P is the floor reached holding keys 1..P, so doors after P are shut. Every
// rule is guarded by rule(Name): solved with every rule assumed, and an unsatisfiable answer names the rules in conflict.
const TCHAR* const Rules = TEXT(R"ASP(
cell(1..w,1..h). k(1..keys). phase(0..keys).
adj(X,Y,X+1,Y) :- cell(X,Y), cell(X+1,Y).  adj(X,Y,X-1,Y) :- cell(X,Y), cell(X-1,Y).
adj(X,Y,X,Y+1) :- cell(X,Y), cell(X,Y+1).  adj(X,Y,X,Y-1) :- cell(X,Y), cell(X,Y-1).
border(X,Y) :- cell(X,Y), X=1.  border(X,Y) :- cell(X,Y), X=w.  border(X,Y) :- cell(X,Y), Y=1.  border(X,Y) :- cell(X,Y), Y=h.
{ floor(X,Y) } :- cell(X,Y), not border(X,Y).
1 { start(X,Y) : floor(X,Y) } 1.  1 { goal(X,Y) : floor(X,Y) } 1.
1 { key(I,X,Y) : floor(X,Y) } 1 :- k(I).  1 { door(I,X,Y) : floor(X,Y) } 1 :- k(I).
{ treasure(X,Y) : floor(X,Y) }.
:- rule(distinct_items), cell(X,Y), #count{ s:start(X,Y); g:goal(X,Y); k,I:key(I,X,Y); d,I:door(I,X,Y); t:treasure(X,Y) } > 1.
shut(P,X,Y) :- phase(P), door(I,X,Y), I > P.
reach(0,X,Y) :- start(X,Y).
reach(P,X,Y) :- phase(P), P > 0, reach(P-1,X,Y).
reach(P,X2,Y2) :- reach(P,X,Y), adj(X,Y,X2,Y2), floor(X2,Y2), not shut(P,X2,Y2).
:- rule(keys_reachable), key(I,X,Y), not reach(I-1,X,Y).
:- rule(doors_needed), key(I,X,Y), I > 1, reach(I-2,X,Y).
:- rule(doors_needed), goal(X,Y), reach(keys-1,X,Y).
:- rule(goal_reachable), goal(X,Y), not reach(keys,X,Y).
:- rule(treasures_reachable), treasure(X,Y), not reach(keys,X,Y).
:- rule(treasure_count), #count{ X,Y : treasure(X,Y) } != treasures.
:- rule(floor_min), #count{ X,Y : floor(X,Y) } < minfloor.
:- rule(floor_max), #count{ X,Y : floor(X,Y) } > maxfloor.
:- rule(goal_far), start(X1,Y1), goal(X2,Y2), |X1-X2|+|Y1-Y2| < mindist.
:- rule(no_pockets), floor(X,Y), not reach(keys,X,Y).
choke(X,Y) :- door(_,X,Y), not floor(X-1,Y), not floor(X+1,Y).
choke(X,Y) :- door(_,X,Y), not floor(X,Y-1), not floor(X,Y+1).
:- rule(door_chokepoint), door(_,X,Y), not choke(X,Y).
:- rule(no_open_2x2), floor(X,Y), floor(X+1,Y), floor(X,Y+1), floor(X+1,Y+1).
{ rule(R) } :- name(R).
#show floor/2. #show start/2. #show goal/2. #show key/3. #show door/3. #show treasure/2.
)ASP");
} // namespace

const TArray<FString>& RuleNames()
{
    static const TArray<FString> Names = {TEXT("distinct_items"), TEXT("keys_reachable"), TEXT("doors_needed"), TEXT("goal_reachable"),
                                          TEXT("treasures_reachable"), TEXT("treasure_count"), TEXT("floor_min"), TEXT("floor_max"),
                                          TEXT("goal_far"), TEXT("no_pockets"), TEXT("door_chokepoint"), TEXT("no_open_2x2")};
    return Names;
}

FString Program(const FSpec& Spec)
{
    FString Out = FString::Printf(TEXT("#const w=%d. #const h=%d. #const keys=%d. #const treasures=%d. #const minfloor=%d. "
                                       "#const maxfloor=%d. #const mindist=%d.\n"),
                                  Spec.Width, Spec.Height, Spec.Keys, Spec.Treasures, Spec.MinFloor, Spec.MaxFloor, Spec.MinDistance);
    for (const FString& Name : RuleNames())
    {
        Out += FString::Printf(TEXT("name(%s). "), *Name);
    }
    return Out + Rules;
}

TArray<TPair<TArray<FString>, FString>> Lint(const FSpec& Spec)
{
    TArray<TPair<TArray<FString>, FString>> Out;
    const auto Conflict = [&Out](TArray<FString> Needed, FString Why) { Out.Emplace(MoveTemp(Needed), MoveTemp(Why)); };
    const int32 Inside = FMath::Max(Spec.Width - 2, 0) * FMath::Max(Spec.Height - 2, 0);
    const int32 Items = 2 + 2 * Spec.Keys + Spec.Treasures;
    // Each conflict holds only the rules it needs: dropping any one of them lets the rest hold.
    if (Spec.MinFloor > Spec.MaxFloor && Spec.MinFloor <= Inside)
    {
        Conflict({TEXT("floor_min"), TEXT("floor_max")}, FString::Printf(TEXT("minFloor %d is more than maxFloor %d"), Spec.MinFloor, Spec.MaxFloor));
    }
    if (Spec.MinFloor > Inside)
    {
        Conflict({TEXT("floor_min")}, FString::Printf(TEXT("minFloor %d is more than the %d cells inside the border"), Spec.MinFloor, Inside));
    }
    const int32 Limit = FMath::Min(Spec.MaxFloor, Inside);
    if (Items > Limit)
    {
        // floor_max is in it only when the grid alone would hold the items; treasure_count only when the items
        // without treasures would fit.
        TArray<FString> Needed{TEXT("distinct_items")};
        if (Spec.Treasures > 0 && Items - Spec.Treasures <= Limit) Needed.Add(TEXT("treasure_count"));
        if (Items <= Inside) Needed.Add(TEXT("floor_max"));
        Conflict(Needed,
                 FString::Printf(TEXT("start, goal, %d keys, %d doors and %d treasures need %d cells of their own, more than the %d floor "
                                      "cells allowed"), Spec.Keys, Spec.Keys, Spec.Treasures, Items, Limit));
    }
    const int32 Farthest = FMath::Max(Spec.Width - 3, 0) + FMath::Max(Spec.Height - 3, 0);
    if (Spec.MinDistance > Farthest)
    {
        Conflict({TEXT("goal_far")}, FString::Printf(TEXT("minDistance %d is more than the %d cells between the farthest corners inside "
                                                          "the border"), Spec.MinDistance, Farthest));
    }
    else if (Spec.MinDistance + 1 > Limit)
    {
        // A walk from start to goal that far apart steps on at least minDistance + 1 floor cells, which the grid has
        // (they are within its farthest corners), so maxFloor is the limit.
        Conflict({TEXT("goal_far"), TEXT("goal_reachable"), TEXT("floor_max")}, FString::Printf(TEXT("a walk from the start to a goal %d cells away needs %d floor cells, more than the %d allowed"),
                                         Spec.MinDistance, Spec.MinDistance + 1, Limit));
    }
    return Out;
}
} // namespace McpDungeon
