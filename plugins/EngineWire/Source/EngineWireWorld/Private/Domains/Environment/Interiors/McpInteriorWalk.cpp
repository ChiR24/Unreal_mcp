// Copyright (c) 2025 EngineWire Contributors
//
// The walk in compile_interior (McpInteriorModelPrivate.h), as a logic-based Benders decomposition (Hooker and Ottosson):
// CP-SAT lays the room without it, and the walk is checked exactly on what was laid. The floor is a grid of cells a
// sixth of a walkway across; a person stands on a block of cells a walkway wide (every cell free of every item and on
// floor a door reaches) and steps a cell at a time from a block holding a door's opening. An item is reached when a block
// walked meets its zone (before its front, or beside it). When one is not, the blocks walked are R and a cut-set goes back:
//   reach(i) -> stand(b) for some b in Exits  or  zone(i) meets R,
// Exits being the blocks beside R (or at a door) that nothing could be stood on then. Any walk from a door to the item
// either stays in R, so its last block is in R and meets the zone, or leaves R first through a block of Exits, which it
// stands on; so the cut holds in every layout that walks, and a layout the cuts allow and the walk passes is exact.
// The check and its cuts (R grown past the walked floor too) are in McpInteriorWalkCheck.cpp.
#include "Domains/Environment/Interiors/McpInteriorModelPrivate.h"

namespace McpInterior
{
FWalk WalkGrid(const FLayoutSpec& Spec, int32 W, int32 D)
{
    FWalk Walk;
    if (Spec.Room.Doors.Num() == 0 || Spec.Items.Num() == 0) return Walk;
    const int32 Way = FMath::CeilToInt(Spec.Room.WalkwayCm - 1e-6);
    Walk.C = FMath::Max(FMath::Max(5, FMath::DivideAndRoundUp(Way, 6)), FMath::DivideAndRoundUp(FMath::Max(W, D), 120));
    Walk.K = FMath::Max(1, FMath::DivideAndRoundUp(Way, Walk.C));
    Walk.NX = FMath::DivideAndRoundUp(W, Walk.C);
    Walk.NY = FMath::DivideAndRoundUp(D, Walk.C);
    if (Walk.NX < Walk.K || Walk.NY < Walk.K) return FWalk(); // narrower than a walkway: the zones already say no walkway fits
    TArray<FIntRect> Blocked = Spec.Unreached, Doors;
    FBuilt Frame;
    Frame.W = W;
    Frame.D = D;
    for (const McpBoxSat::FFootprint& Obstacle : Spec.Obstacles) Blocked.Add(BoxOf(Frame, Spec, Obstacle));
    // Each door's landing on whole cells: the cells its landing meets along the wall, a block deep from it, so the
    // blocks a walk begins on lie inside floor kept clear.
    for (const FDoor& Door : Spec.Room.Doors)
    {
        Doors.Add(BoxOf(Frame, Spec, Spec.Room.DoorZone(Door)));
        const FIntRect Land = BoxOf(Frame, Spec, Spec.Room.Landing(Door));
        const int32 Deep = Walk.K * Walk.C;
        const auto Snap = [&](int32 Lo, int32 Hi, int32 Size) { return FIntPoint(Lo / Walk.C * Walk.C, FMath::Min(FMath::DivideAndRoundUp(Hi, Walk.C) * Walk.C, Size)); };
        FIntRect Cells;
        if (FMath::Abs(Door.Inward.Y) > 0.5)
        {
            const FIntPoint Along = Snap(Land.Min.X, Land.Max.X, W);
            Cells = Door.Inward.Y > 0.0 ? FIntRect(Along.X, 0, Along.Y, FMath::Min(Deep, D)) : FIntRect(Along.X, FMath::Max(0, (Walk.NY - Walk.K) * Walk.C), Along.Y, D);
        }
        else
        {
            const FIntPoint Along = Snap(Land.Min.Y, Land.Max.Y, D);
            Cells = Door.Inward.X > 0.0 ? FIntRect(0, Along.X, FMath::Min(Deep, W), Along.Y) : FIntRect(FMath::Max(0, (Walk.NX - Walk.K) * Walk.C), Along.X, W, Along.Y);
        }
        Walk.Landings.Add(Cells);
        Doors.Add(Cells);
    }
    Walk.Open.Init(true, Walk.NX * Walk.NY);
    Walk.InDoor.Init(false, Walk.NX * Walk.NY);
    for (int32 Y = 0; Y < Walk.NY; ++Y)
    {
        for (int32 X = 0; X < Walk.NX; ++X)
        {
            const FIntRect Cell = Walk.Cell(X, Y, W, D);
            Walk.Open[Y * Walk.NX + X] = !Blocked.ContainsByPredicate([&](const FIntRect& Box) { return FWalk::Meets(Cell, Box); });
            Walk.InDoor[Y * Walk.NX + X] = Doors.ContainsByPredicate([&](const FIntRect& Box) { return FWalk::Meets(Cell, Box); });
        }
    }
    // A walk begins on a block inside a door's landing.
    Walk.BX = Walk.NX - Walk.K + 1;
    Walk.BY = Walk.NY - Walk.K + 1;
    Walk.Door.Init(false, Walk.BX * Walk.BY);
    for (int32 Block = 0; Block < Walk.Door.Num(); ++Block)
    {
        const int32 X = Block % Walk.BX * Walk.C, Y = Block / Walk.BX * Walk.C;
        const FIntRect Box(X, Y, FMath::Min(X + Walk.K * Walk.C, W), FMath::Min(Y + Walk.K * Walk.C, D));
        Walk.Door[Block] = Walk.Landings.ContainsByPredicate([&](const FIntRect& Land) { return Land.Contains(Box.Min) && Box.Max.X <= Land.Max.X && Box.Max.Y <= Land.Max.Y; });
    }
    return Walk;
}

void AddWalkCells(FBuilt& B, const FLayoutSpec& Spec, const FWalk& Walk, const TArray<FWalkCut>& Cuts, TArray<int32>& FitX, TArray<int32>& FitY)
{
    using McpCpSat::FExpr;
    McpCpSat::FModel& M = B.M;
    // stand(b): the block's box present while stood on, so no item meets it (every cell of it free is the same as its
    // box free). Blocks a cell apart overlap, so they cannot share one no-overlap; blocks whose corners agree modulo a
    // block's side tile the floor and can: one no-overlap per such family, with the items' boxes as fit holds them.
    TMap<int32, TPair<TArray<int32>, TArray<int32>>> Families;
    for (const FWalkCut& Cut : Cuts)
    {
        for (const int32 Block : Cut.Exits)
        {
            if (B.Stand.Contains(Block)) continue;
            const int32 S = M.NewBool();
            const FIntRect Box = Walk.Block(Block, B.W, B.D);
            TPair<TArray<int32>, TArray<int32>>& Family = Families.FindOrAdd(Block % Walk.BX % Walk.K + Block / Walk.BX % Walk.K * Walk.K);
            Family.Key.Add(M.Interval(FExpr::Const(Box.Min.X), Box.Width(), S));
            Family.Value.Add(M.Interval(FExpr::Const(Box.Min.Y), Box.Height(), S));
            B.Stand.Add(Block, S);
        }
    }
    for (TPair<int32, TPair<TArray<int32>, TArray<int32>>>& Family : Families)
    {
        TArray<int32> X(FitX.GetData(), B.X.Num()), Y(FitY.GetData(), B.X.Num());
        X.Append(Family.Value.Key);
        Y.Append(Family.Value.Value);
        M.NoOverlap2D(X, Y);
    }
}

void AddWalkCuts(FBuilt& B, const FWalk& Walk, const TArray<FWalkCut>& Cuts)
{
    using McpCpSat::FExpr;
    McpCpSat::FModel& M = B.M;
    for (const FWalkCut& Cut : Cuts)
    {
        const int32 Reach = B.ReachOf[Cut.Item];
        const TArray<int32>& Z = B.Zone[Cut.Item];
        TArray<int32> Ways;
        for (const int32 Block : Cut.Exits) Ways.Add(B.Stand[Block]);
        for (const FIntRect& Box : Cut.Inside)
        {
            // Its zone meets this floor: max x past its min x, min x short of its max x, and so on in y.
            const int32 At = M.NewBool();
            M.Linear(FExpr::Var(Z[1]), Box.Min.X + 1, MAX_int32, {At});
            M.Linear(FExpr::Var(Z[0]), MIN_int32, Box.Max.X - 1, {At});
            M.Linear(FExpr::Var(Z[3]), Box.Min.Y + 1, MAX_int32, {At});
            M.Linear(FExpr::Var(Z[2]), MIN_int32, Box.Max.Y - 1, {At});
            Ways.Add(At);
        }
        if (Ways.Num() == 0) M.Implies(Reach, {McpCpSat::Not(Reach)});
        else M.BoolOr(Ways, {Reach});
    }
}
} // namespace McpInterior
