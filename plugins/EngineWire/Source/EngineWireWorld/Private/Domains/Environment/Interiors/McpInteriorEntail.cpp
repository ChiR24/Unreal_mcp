// Copyright (c) 2025 EngineWire Contributors
//
// Entailment on the CP-SAT model (McpInterior.h): the rules a call checks entail a rule of the user's brief when no
// layout holds them all and breaks it. Spec.Break is that rule's negation, added to the model the call's rules build:
//   near    the gaps along x and y, each at most the larger of the two boxes' gaps on that axis (and 0), sum to N or more
//           (the model's near holds them under N: its exact complement in whole cm);
//   facing  at the turn the subject takes, one of facing's rows (McpInteriorRelations.cpp) fails;
//   wall    its back off the wall behind it at the turn it takes;
//   corner  that, or neither side flush with a wall;
//   center  one of its sides within a walkway of a wall.
// Breaks solves it (walk cut in, on the solver's grid): no layout proves the rule entailed; a layout is a room that
// holds every rule checked and breaks it.
#include "Domains/Environment/Interiors/McpInteriorModelPrivate.h"
#include "Domains/Environment/Interiors/McpInteriorBrief.h"

namespace McpInterior
{
using McpCpSat::FExpr;

namespace
{
void BreakNear(FBuilt& B, const FRelation& Rel)
{
    McpCpSat::FModel& M = B.M;
    FExpr Sum;
    for (const bool bX : {true, false})
    {
        const int32 Gap = M.NewInt(0, bX ? B.W : B.D);
        const auto Var = [&](int32 I) { return bX ? B.X[I] : B.Y[I]; };
        const auto Size = [&](int32 I) { return bX ? B.Sx(I) : B.Sy(I); };
        // Gap is 0, or the other's near side less this one's far side, either way round: at most the largest of them.
        const int32 Zero = M.NewBool(), Ahead = M.NewBool(), Behind = M.NewBool();
        M.BoolOr({Zero, Ahead, Behind});
        M.Linear(FExpr::Var(Gap), 0, 0, {Zero});
        const int32 A = Rel.Subject, O = Rel.Object;
        M.Linear(Plus(FExpr::Var(Gap).Add(Var(O), -1).Add(Var(A), 1), Size(A)), MIN_int32, 0, {Ahead});
        M.Linear(Plus(FExpr::Var(Gap).Add(Var(A), -1).Add(Var(O), 1), Size(O)), MIN_int32, 0, {Behind});
        Sum.Add(Gap, 1);
    }
    M.Linear(Sum, FMath::Max(0, FMath::FloorToInt(Rel.Within)), MAX_int32);
}

void BreakFacing(FBuilt& B, const FRelation& Rel)
{
    McpCpSat::FModel& M = B.M;
    for (int32 Q = 0; Q < 4; ++Q)
    {
        FExpr Mid;
        TArray<int32> Fails;
        for (const TPair<FExpr, int64>& Row : FacingRows(B, Rel, Q, Mid))
        {
            Fails.Add(M.NewBool());
            M.Linear(Row.Key, MIN_int32, Row.Value - 1, {Fails.Last()});
        }
        M.BoolOr(Fails, {B.R[Rel.Subject][Q]});
    }
}

void BreakPlace(FBuilt& B, const FLayoutSpec& Spec, int32 I, EPlace Place)
{
    McpCpSat::FModel& M = B.M;
    const FIntPoint S = B.Size[I];
    const TArray<int32>& Q = B.R[I];
    const FExpr X = FExpr::Var(B.X[I]), Y = FExpr::Var(B.Y[I]);
    if (Place == EPlace::Center)
    {
        const int32 Walk = FMath::CeilToInt(Spec.Room.WalkwayCm - 1e-6);
        TArray<int32> Near;
        for (int32 K = 0; K < 4; ++K) Near.Add(M.NewBool());
        M.BoolOr(Near);
        M.Linear(X, MIN_int32, Walk - 1, {Near[0]});
        M.Linear(Y, MIN_int32, Walk - 1, {Near[1]});
        M.Linear(Plus(X, B.Sx(I)), B.W - Walk + 1, MAX_int32, {Near[2]});
        M.Linear(Plus(Y, B.Sy(I)), B.D - Walk + 1, MAX_int32, {Near[3]});
        return;
    }
    // Off the wall behind it (its back, at the turn it takes); for a corner, or neither side against a wall.
    const int32 OffWall = M.NewBool(), OffSide = Place == EPlace::Corner ? M.NewBool() : OffWall;
    M.BoolOr({OffWall, OffSide});
    M.Linear(X, 1, MAX_int32, {OffWall, Q[0]});
    M.Linear(Y, 1, MAX_int32, {OffWall, Q[1]});
    M.Linear(X, MIN_int32, B.W - S.X - 1, {OffWall, Q[2]});
    M.Linear(Y, MIN_int32, B.D - S.X - 1, {OffWall, Q[3]});
    if (Place != EPlace::Corner) return;
    for (const int32 Turn : {0, 2}) M.Linear(Y, 1, B.D - S.Y - 1, {OffSide, Q[Turn]});
    for (const int32 Turn : {1, 3}) M.Linear(X, 1, B.W - S.Y - 1, {OffSide, Q[Turn]});
}
} // namespace

void AddBreak(FBuilt& B, const FLayoutSpec& Spec)
{
    const FBreak& Break = Spec.Break;
    if (!Break.IsSet()) return;
    if (Spec.Items.IsValidIndex(Break.Item) && Break.Place != EPlace::Any) BreakPlace(B, Spec, Break.Item, Break.Place);
    const FRelation& Rel = Break.Relation;
    if (!Spec.Items.IsValidIndex(Rel.Subject) || !Spec.Items.IsValidIndex(Rel.Object)) return;
    if (Rel.Kind == TEXT("near")) BreakNear(B, Rel);
    else if (Rel.Kind == TEXT("facing")) BreakFacing(B, Rel);
}

EOutcome Breaks(const FLayoutSpec& Spec, double Seconds)
{
    FLayoutSpec Trial = Spec;
    Trial.BudgetSeconds = FMath::Max(0.5, Seconds);
    Trial.Hint.Reset();
    return Solve(Trial, {}, {}, nullptr, false).Outcome;
}
} // namespace McpInterior
