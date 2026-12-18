// Copyright (c) 2025 EngineWire Contributors
// The room program's CP-SAT model (McpFloorPlanProgramModel.h): each room a rectangle W x H = A on the grid, the
// storeys tiling the footprint, the doors, windows, entrance and flights asked, and the Benders cuts so far.
#include "Domains/Environment/FloorPlans/McpFloorPlanProgramModel.h"

namespace McpFloorPlan
{
namespace Program
{
namespace
{
using McpCpSat::FExpr;

// Lo .. Lo + Len and Lo2 .. Lo2 + Len2 overlap by at least D, while Enforce holds.
void Overlap(McpCpSat::FModel& M, int32 Lo, int32 Len, int32 Lo2, int32 Len2, int64 D, int32 Enforce)
{
    M.Linear(FExpr::Var(Len), D, MAX_int32, {Enforce});
    M.Linear(FExpr::Var(Len2), D, MAX_int32, {Enforce});
    M.Linear(FExpr::Var(Lo).Add(Len, 1).Add(Lo2, -1), D, MAX_int32, {Enforce});
    M.Linear(FExpr::Var(Lo2).Add(Len2, 1).Add(Lo, -1), D, MAX_int32, {Enforce});
}

int32 Meet(FBuild& B, int32 I, int32 J, int64 D)
{
    const FIntPoint Key(FMath::Min(I, J), FMath::Max(I, J));
    if (const int32* Known = B.Adj.Find(Key)) return *Known;
    McpCpSat::FModel& M = B.M;
    const FVars &P = B.R[Key.X], &Q = B.R[Key.Y];
    const int32 Any = M.NewBool();
    TArray<int32> Ways;
    for (int32 Dir = 0; Dir < 4; ++Dir)
    {
        const int32 L = M.NewBool();
        Ways.Add(L);
        // Q beyond P along x (0) or before it (1), or along y (2, 3), the two overlapping along the other axis by D.
        const bool bX = Dir < 2;
        const FVars &First = Dir % 2 == 0 ? P : Q, &Second = Dir % 2 == 0 ? Q : P;
        M.Linear(FExpr::Var(bX ? First.X : First.Y).Add(bX ? First.W : First.H, 1).Add(bX ? Second.X : Second.Y, -1), 0, 0, {L});
        Overlap(M, bX ? P.Y : P.X, bX ? P.H : P.W, bX ? Q.Y : Q.X, bX ? Q.H : Q.W, D, L);
    }
    M.BoolOr(Ways, {Any});
    B.Adj.Add(Key, Any);
    return Any;
}
} // namespace

FBuild Build(const FAsk& Ask, int32 Wc, int32 Hc, const TArray<TArray<int32>>& Cuts, const TArray<FIntRect>& Hint)
{
    FBuild B;
    McpCpSat::FModel& M = B.M;
    const double Cell2 = Ask.Grid * Ask.Grid;
    const int64 Door = Ask.Cells(Ask.Door + 2.0 * Ask.Thickness), Window = Ask.Cells(Ask.Window + 2.0 * Ask.Thickness);
    TArray<TArray<int32>> XsOf, YsOf;
    TArray<FExpr> AreaOf;
    XsOf.SetNum(Ask.Heights.Num());
    YsOf.SetNum(Ask.Heights.Num());
    AreaOf.SetNum(Ask.Heights.Num());
    for (const FAskRoom& Room : Ask.Rooms)
    {
        FVars V;
        const int32 Side = FMath::Max(1, Ask.Cells(Room.MinSide));
        V.X = M.NewInt(0, Wc, Room.Name + TEXT(".x"));
        V.Y = M.NewInt(0, Hc, Room.Name + TEXT(".y"));
        // A shortest side longer than the footprint leaves the model infeasible (X + W <= Wc), not clamped.
        V.W = M.NewInt(Side, FMath::Max(Side, Wc));
        V.H = M.NewInt(Side, FMath::Max(Side, Hc));
        const int64 Lo = FMath::FloorToInt64(Room.MinArea / Cell2), Hi = FMath::CeilToInt64(Room.MaxArea / Cell2), Target = FMath::RoundToInt64(Room.Target / Cell2);
        V.A = M.NewInt(FMath::Max<int64>(Lo, 1), FMath::Min<int64>(Hi, int64(Wc) * Hc));
        M.Product(FExpr::Var(V.A), FExpr::Var(V.W), FExpr::Var(V.H));
        M.Linear(FExpr::Var(V.X).Add(V.W, 1), 0, Wc);
        M.Linear(FExpr::Var(V.Y).Add(V.H, 1), 0, Hc);
        // The longer side at most MaxAspect times the shorter, in tenths.
        const int64 Ratio = FMath::RoundToInt64(10.0 * Room.MaxAspect);
        M.Linear(FExpr::Var(V.W, 10).Add(V.H, -Ratio), MIN_int32, 0);
        M.Linear(FExpr::Var(V.H, 10).Add(V.W, -Ratio), MIN_int32, 0);
        // Its miss of the area asked: Miss >= |A - Target|.
        const int32 Miss = M.NewInt(0, int64(Wc) * Hc);
        M.Linear(FExpr::Var(Miss).Add(V.A, -1), -Target, MAX_int32);
        M.Linear(FExpr::Var(Miss).Add(V.A, 1), Target, MAX_int32);
        B.Misses.Add(Miss, 1);
        XsOf[Room.Storey].Add(M.Interval(FExpr::Var(V.X), FExpr::Var(V.W)));
        YsOf[Room.Storey].Add(M.Interval(FExpr::Var(V.Y), FExpr::Var(V.H)));
        AreaOf[Room.Storey].Add(V.A, 1);
        // Its four outer sides, each with a stretch of wall a window wide.
        TArray<int32> Sides;
        for (int32 S = 0; S < 4; ++S)
        {
            const int32 L = M.NewBool();
            Sides.Add(L);
            const bool bX = S < 2;
            if (S == 0) M.Linear(FExpr::Var(V.X).Add(V.W, 1), Wc, Wc, {L});
            if (S == 1) M.Linear(FExpr::Var(V.X), 0, 0, {L});
            if (S == 2) M.Linear(FExpr::Var(V.Y).Add(V.H, 1), Hc, Hc, {L});
            if (S == 3) M.Linear(FExpr::Var(V.Y), 0, 0, {L});
            M.Linear(FExpr::Var(bX ? V.H : V.W), Window, MAX_int32, {L});
        }
        B.Outer.Add(Sides);
        const int32 I = B.R.Add(V);
        if (Room.bOutside) M.BoolOr(Sides);
        if (Hint.IsValidIndex(I))
        {
            M.Hint(V.X, Hint[I].Min.X);
            M.Hint(V.Y, Hint[I].Min.Y);
            M.Hint(V.W, Hint[I].Width());
            M.Hint(V.H, Hint[I].Height());
        }
    }
    // Every storey tiles the footprint: nothing overlaps, and the areas sum to it.
    for (int32 S = 0; S < Ask.Heights.Num(); ++S)
    {
        M.NoOverlap2D(XsOf[S], YsOf[S]);
        M.Linear(AreaOf[S], int64(Wc) * Hc, int64(Wc) * Hc);
    }
    // The entrance: a door wide stretch of one outer side (the side asked, else any); with a window asked too, a
    // second outer side or that one long enough for both.
    {
        const FVars& V = B.R[Ask.Entrance];
        const int64 Both = Ask.Cells(Ask.Door + Ask.Window + 3.0 * Ask.Thickness);
        for (int32 S = 0; S < 4; ++S)
        {
            const int32 L = M.NewBool(), Long = M.NewBool();
            B.Entry.Add(L);
            const bool bX = S < 2;
            if (Ask.EntranceSide != INDEX_NONE && S != Ask.EntranceSide) M.Linear(FExpr::Var(L), 0, 0);
            if (S == 0) M.Linear(FExpr::Var(V.X).Add(V.W, 1), Wc, Wc, {L});
            if (S == 1) M.Linear(FExpr::Var(V.X), 0, 0, {L});
            if (S == 2) M.Linear(FExpr::Var(V.Y).Add(V.H, 1), Hc, Hc, {L});
            if (S == 3) M.Linear(FExpr::Var(V.Y), 0, 0, {L});
            M.Linear(FExpr::Var(bX ? V.H : V.W), Door, MAX_int32, {L});
            M.Linear(FExpr::Var(bX ? V.H : V.W), Both, MAX_int32, {Long});
            if (Ask.Rooms[Ask.Entrance].bOutside) M.BoolOr({-L - 1, -B.Outer[Ask.Entrance][S] - 1, Long});
        }
        M.BoolOr(B.Entry);
    }
    for (const FIntPoint& Pair : Ask.Adjacent) M.BoolOr({Meet(B, Pair.X, Pair.Y, Door)});
    // A flight joins its rooms where both hold it with a landing at each end (inside their walls), and a passage
    // round it beside: the two overlap by that much along the flight and across it, laid along x or along y.
    for (const FAskStair& Stair : Ask.Stairs)
    {
        const double Width = Ask.StairWidth(Stair), Land = FMath::Max(100.0, Width);
        const int64 Along = Ask.Cells(Ask.Run(Stair) + 2.0 * Land + Ask.Thickness), Across = Ask.Cells(Width + Ask.Door + Ask.Thickness) + Stair.Slack;
        const FVars &P = B.R[Stair.From], &Q = B.R[Stair.To];
        const int32 AlongX = M.NewBool(), AlongY = M.NewBool();
        M.BoolOr({AlongX, AlongY});
        Overlap(M, P.X, P.W, Q.X, Q.W, Along, AlongX);
        Overlap(M, P.Y, P.H, Q.Y, Q.H, Across, AlongX);
        Overlap(M, P.X, P.W, Q.X, Q.W, Across, AlongY);
        Overlap(M, P.Y, P.H, Q.Y, Q.H, Along, AlongY);
    }
    // The Benders cuts: some room of each unjoined set shares a wall a door wide with a room outside it.
    for (const TArray<int32>& Cut : Cuts)
    {
        TArray<int32> Ways;
        for (int32 I = 0; I < Ask.Rooms.Num(); ++I)
        {
            if (!Cut.Contains(I)) continue;
            for (int32 J = 0; J < Ask.Rooms.Num(); ++J)
            {
                if (Ask.Rooms[J].Storey == Ask.Rooms[I].Storey && !Cut.Contains(J)) Ways.Add(Meet(B, I, J, Door));
            }
        }
        M.BoolOr(Ways);
    }
    M.Minimize(B.Misses);
    return B;
}
} // namespace Program
} // namespace McpFloorPlan
