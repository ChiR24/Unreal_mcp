// Copyright (c) 2025 EngineWire Contributors
//
// compile_interior's CP-SAT model (McpInterior.h), in whole centimetres from the room's corner. Each floor item is a box
// at (x, y) turned by one of four literals; its sides are a and b swapped on an odd turn, so its size is linear in one
// literal. Each rule is a literal assumed true, so an infeasible model names the rules it needs:
//   fit       the items' boxes (and the obstacles') in one no-overlap-2D, present while fit holds;
//   doors     each door's clearance a box in it, present while doors holds;
//   place(i)  its back flush with a wall at its turn, a side flush with another in a corner, a walkway off every wall
//             in the centre;
//   reach(i)  a square a walkway across where a person stands to reach it: against its front at the turn it takes (or
//             a side beside it it picks, left or right of its front, for a piece reached at a side), over the middle of that side, present while that pose and
//             reach(i) hold, inside the room, clear of every other item and obstacle (zones may share floor: walkways are shared) and off the floor
//             the nav mesh found no door reaches;
//   walk      the cut-sets the walk found (McpInteriorWalk.cpp): a person a walkway wide walks from a door to each
//             reach(i) item's zone, checked on each layout and cut into the model where it fails;
//   relation  near: the gaps along x and y, whose sum bounds the Euclidean gap, within N; facing: the line ahead of
//             its centre meets the other's box (expect's own test), as four linear rows, one per turn.
// The objective is the soft side (Infinigen's soft constraints): the near gaps and the facing pieces' offsets from
// square on, in cm. Cuts are the nav mesh's no-goods: not all of these items within Slack cm of where they stood.
#include "Domains/Environment/Interiors/McpInteriorModelPrivate.h"

namespace McpInterior
{
FIntPoint SizeOf(const FItem& Item)
{
    return FIntPoint(FMath::Max(1, FMath::CeilToInt(2.0 * Item.Half.X - 0.01)), FMath::Max(1, FMath::CeilToInt(2.0 * Item.Half.Y - 0.01)));
}

McpCpSat::FExpr FBuilt::Sx(int32 I) const
{
    const FIntPoint S = Size[I];
    return McpCpSat::FExpr::Const(S.X).Add(Odd[I], S.Y - S.X);
}

McpCpSat::FExpr FBuilt::Sy(int32 I) const
{
    const FIntPoint S = Size[I];
    return McpCpSat::FExpr::Const(S.Y).Add(Odd[I], S.X - S.Y);
}

namespace
{
McpCpSat::FExpr Plus(McpCpSat::FExpr A, const McpCpSat::FExpr& B, int64 Scale = 1)
{
    for (int32 K = 0; K < B.Vars.Num(); ++K) A.Add(B.Vars[K], B.Coeffs[K] * Scale);
    A.Offset += B.Offset * Scale;
    return A;
}

int32 Rule(FBuilt& B, const FString& Name)
{
    const int32 Literal = B.M.NewBool(Name);
    B.Rules.Add(Name);
    B.RuleLiterals.Add(Literal);
    return Literal;
}

} // namespace

FIntRect BoxOf(const FBuilt& B, const FLayoutSpec& Spec, const McpBoxSat::FFootprint& Foot)
{
    const double C = FMath::Abs(FMath::Cos(Foot.Yaw)), S = FMath::Abs(FMath::Sin(Foot.Yaw));
    const FVector2D Ext(Foot.Half.X * C + Foot.Half.Y * S, Foot.Half.X * S + Foot.Half.Y * C);
    const FVector2D Lo = Foot.Center - Ext - Spec.Room.Min, Hi = Foot.Center + Ext - Spec.Room.Min;
    return FIntRect(FMath::Clamp(FMath::FloorToInt(Lo.X), 0, B.W), FMath::Clamp(FMath::FloorToInt(Lo.Y), 0, B.D),
                    FMath::Clamp(FMath::CeilToInt(Hi.X), 0, B.W), FMath::Clamp(FMath::CeilToInt(Hi.Y), 0, B.D));
}

FBuilt Build(const FLayoutSpec& Spec, const TArray<FCut>& Cuts, const FWalk& Grid, const TArray<FWalkCut>& WalkCuts)
{
    using McpCpSat::FExpr;
    FBuilt B;
    McpCpSat::FModel& M = B.M;
    B.W = FMath::FloorToInt(Spec.Room.Max.X - Spec.Room.Min.X + 1e-6);
    B.D = FMath::FloorToInt(Spec.Room.Max.Y - Spec.Room.Min.Y + 1e-6);
    const int32 Walk = FMath::CeilToInt(Spec.Room.WalkwayCm - 1e-6);
    const int32 N = Spec.Items.Num();
    const int32 Fit = Rule(B, TEXT("fit")), Doors = Rule(B, TEXT("doors"));
    TArray<int32> FitX, FitY, SolidX, SolidY; // SolidX/Y: every item and obstacle, always present, for the front zones
    for (int32 I = 0; I < N; ++I)
    {
        B.Size.Add(SizeOf(Spec.Items[I]));
        TArray<int32>& Turns = B.R.AddDefaulted_GetRef();
        for (int32 Q = 0; Q < 4; ++Q) Turns.Add(M.NewBool());
        M.ExactlyOne(Turns);
        // Odd: a quarter or three quarters turned, its sides swapped (an interval's size takes one variable).
        B.Odd.Add(M.NewBool());
        M.Linear(FExpr::Var(B.Odd[I]).Add(Turns[1], -1).Add(Turns[3], -1), 0, 0);
        B.X.Add(M.NewInt(0, B.W, Spec.Items[I].Name + TEXT(".x")));
        B.Y.Add(M.NewInt(0, B.D, Spec.Items[I].Name + TEXT(".y")));
        M.Linear(Plus(FExpr::Var(B.X[I]), B.Sx(I)), 0, B.W);
        M.Linear(Plus(FExpr::Var(B.Y[I]), B.Sy(I)), 0, B.D);
        FitX.Add(M.Interval(FExpr::Var(B.X[I]), B.Sx(I), Fit));
        FitY.Add(M.Interval(FExpr::Var(B.Y[I]), B.Sy(I), Fit));
        SolidX.Add(M.Interval(FExpr::Var(B.X[I]), B.Sx(I)));
        SolidY.Add(M.Interval(FExpr::Var(B.Y[I]), B.Sy(I)));
        B.Solid.Append({SolidX.Last(), SolidY.Last()});
    }
    for (const McpBoxSat::FFootprint& Obstacle : Spec.Obstacles)
    {
        const FIntRect Box = BoxOf(B, Spec, Obstacle);
        if (Box.Width() <= 0 || Box.Height() <= 0) continue;
        FitX.Add(M.Interval(FExpr::Const(Box.Min.X), Box.Width(), Fit));
        FitY.Add(M.Interval(FExpr::Const(Box.Min.Y), Box.Height(), Fit));
        SolidX.Add(M.Interval(FExpr::Const(Box.Min.X), Box.Width()));
        SolidY.Add(M.Interval(FExpr::Const(Box.Min.Y), Box.Height()));
    }
    for (int32 Index = 0; Index < Spec.Room.Doors.Num(); ++Index)
    {
        const FDoor& Door = Spec.Room.Doors[Index];
        // Its clearance, and where a person comes in at it when the walk is asked: the landing spans the door, so the
        // clearance adds only what lies deeper (the two may not overlap in one no-overlap).
        TArray<FIntRect> Zones{BoxOf(B, Spec, Spec.Room.DoorZone(Door))};
        if (Grid.IsOn())
        {
            const FIntRect& Land = Grid.Landings[Index];
            FIntRect& Clear = Zones[0];
            if (Door.Inward.X > 0.5) Clear.Min.X = FMath::Max(Clear.Min.X, Land.Max.X);
            else if (Door.Inward.X < -0.5) Clear.Max.X = FMath::Min(Clear.Max.X, Land.Min.X);
            else if (Door.Inward.Y > 0.5) Clear.Min.Y = FMath::Max(Clear.Min.Y, Land.Max.Y);
            else Clear.Max.Y = FMath::Min(Clear.Max.Y, Land.Min.Y);
            Zones.Add(Land);
        }
        for (const FIntRect& Box : Zones)
        {
            if (Box.Width() <= 0 || Box.Height() <= 0) continue;
            FitX.Add(M.Interval(FExpr::Const(Box.Min.X), Box.Width(), Doors));
            FitY.Add(M.Interval(FExpr::Const(Box.Min.Y), Box.Height(), Doors));
        }
    }
    AddWalkCells(B, Spec, Grid, WalkCuts, FitX, FitY);
    M.NoOverlap2D(FitX, FitY);
    TArray<int32> FarX, FarY; // the floor no door reaches, which no walkway may cover
    for (const FIntRect& Far : Spec.Unreached)
    {
        FarX.Add(M.Interval(FExpr::Const(Far.Min.X), Far.Width()));
        FarY.Add(M.Interval(FExpr::Const(Far.Min.Y), Far.Height()));
    }

    for (int32 I = 0; I < N; ++I)
    {
        const FItem& It = Spec.Items[I];
        const FIntPoint S = B.Size[I];
        const TArray<int32>& Q = B.R[I];
        const FExpr X = FExpr::Var(B.X[I]), Y = FExpr::Var(B.Y[I]);
        if (It.Place != EPlace::Any)
        {
            const int32 P = Rule(B, FString::Printf(TEXT("place(%d)"), I));
            if (It.Place == EPlace::Center)
            {
                M.Linear(X, Walk, B.W, {P});
                M.Linear(Y, Walk, B.D, {P});
                M.Linear(Plus(X, B.Sx(I)), 0, B.W - Walk, {P});
                M.Linear(Plus(Y, B.Sy(I)), 0, B.D - Walk, {P});
            }
            else
            {
                // Its back to the wall behind it: turned 0 it faces +X, so its back is at x = 0, and so on round.
                M.Linear(X, 0, 0, {P, Q[0]});
                M.Linear(Y, 0, 0, {P, Q[1]});
                M.Linear(X, B.W - S.X, B.W - S.X, {P, Q[2]});
                M.Linear(Y, B.D - S.X, B.D - S.X, {P, Q[3]});
                if (It.Place == EPlace::Corner)
                {
                    const int32 Low = M.NewBool(), High = M.NewBool();
                    M.BoolOr({Low, High}, {P});
                    for (const int32 Turn : {0, 2})
                    {
                        M.Linear(Y, 0, 0, {Low, Q[Turn]});
                        M.Linear(Y, B.D - S.Y, B.D - S.Y, {High, Q[Turn]});
                    }
                    for (const int32 Turn : {1, 3})
                    {
                        M.Linear(X, 0, 0, {Low, Q[Turn]});
                        M.Linear(X, B.W - S.Y, B.W - S.Y, {High, Q[Turn]});
                    }
                }
            }
        }
        const int32 Reach = Rule(B, FString::Printf(TEXT("reach(%d)"), I));
        B.ReachOf.Add(Reach);
        TArray<int32>& Bounds = B.Zone.AddDefaulted_GetRef();
        for (int32 K = 0; K < 4; ++K) Bounds.Add(M.NewInt(-Walk, FMath::Max(B.W, B.D) + Walk));
        // Where a person stands to reach it: a square a walkway across against side Side (+X, +Y, -X, -Y) of its box as
        // turned (odd or not), over the middle of that side; before its front at the turn it takes, or, for a piece
        // reached at a side, on one side beside it (left or right of its front) it picks.
        TArray<int32> Sides;
        if (!It.bFront)
        {
            for (int32 Side = 0; Side < 4; ++Side) Sides.Add(M.NewBool());
            M.ExactlyOne(Sides);
            // Beside it: left or right of its front, so a +X or -X side only at an odd turn (its front along y).
            for (int32 Side = 0; Side < 4; ++Side) M.Implies(Sides[Side], {Side % 2 == 0 ? B.Odd[I] : Not(B.Odd[I])});
        }
        for (int32 Option = 0; Option < (It.bFront ? 4 : 8); ++Option)
        {
            const int32 Side = Option % 4;
            const bool bOdd = It.bFront ? Side % 2 == 1 : Option >= 4;
            if (!It.bFront && (Side % 2 == 0) != bOdd) continue; // not beside it at that turn
            const TArray<int32> When = It.bFront ? TArray<int32>{Q[Side]} : TArray<int32>{bOdd ? B.Odd[I] : McpCpSat::Not(B.Odd[I]), Sides[Side]};
            const FIntPoint Ext = bOdd ? FIntPoint(S.Y, S.X) : S;
            const bool bAcrossX = Side % 2 == 1; // the square slides along x on a +Y or -Y side
            // Squarely before it: the square holds the side's middle, where the piece is used from (a desk's seat, a
            // wardrobe's doors), so a person stands before it and not off past one end of a long one.
            const int32 Along = M.NewInt(-Walk, FMath::Max(B.W, B.D) + Walk);
            const int32 Length = bAcrossX ? Ext.X : Ext.Y;
            M.Linear(FExpr::Var(Along).Add(bAcrossX ? B.X[I] : B.Y[I], -1), (Length + 1) / 2 - Walk, Length / 2, When);
            FExpr StartX = bAcrossX ? FExpr::Var(Along) : X, StartY = bAcrossX ? Y : FExpr::Var(Along);
            const int64 SizeX = Walk, SizeY = Walk;
            if (Side == 0) StartX.Offset += Ext.X;
            if (Side == 1) StartY.Offset += Ext.Y;
            if (Side == 2) StartX.Offset -= Walk;
            if (Side == 3) StartY.Offset -= Walk;
            // The zone's bounds where it is, for the walk to reach.
            M.Linear(Plus(FExpr::Var(Bounds[0]), StartX, -1), 0, 0, When);
            M.Linear(Plus(FExpr::Var(Bounds[1]), StartX, -1), SizeX, SizeX, When);
            M.Linear(Plus(FExpr::Var(Bounds[2]), StartY, -1), 0, 0, When);
            M.Linear(Plus(FExpr::Var(Bounds[3]), StartY, -1), SizeY, SizeY, When);
            const int32 Zone = M.NewBool();
            TArray<int32> Then = When, Or{Zone, McpCpSat::Not(Reach)};
            Then.Add(Reach);
            for (const int32 L : When) Or.Add(McpCpSat::Not(L));
            M.Implies(Zone, Then);
            M.BoolOr(Or);
            M.Linear(StartX, 0, B.W - SizeX, {Zone});
            M.Linear(StartY, 0, B.D - SizeY, {Zone});
            const int32 ZoneX = M.Interval(StartX, SizeX, Zone), ZoneY = M.Interval(StartY, SizeY, Zone);
            for (int32 Other = 0; Other < SolidX.Num(); ++Other)
            {
                if (Other != I) M.NoOverlap2D({ZoneX, SolidX[Other]}, {ZoneY, SolidY[Other]});
            }
            if (FarX.Num() > 0)
            {
                TArray<int32> ZX{ZoneX}, ZY{ZoneY};
                ZX.Append(FarX);
                ZY.Append(FarY);
                M.NoOverlap2D(ZX, ZY);
            }
        }
    }
    AddWalkCuts(B, Grid, WalkCuts);
    AddRelations(B, Spec);
    BreakSymmetry(B, Spec);
    for (const FCut& Cut : Cuts)
    {
        // Not all of them again within Slack of where they stood: for each, a literal for each way of being elsewhere.
        TArray<int32> Away;
        for (const TPair<int32, FPose>& One : Cut.Poses)
        {
            const int32 I = One.Key;
            Away.Add(McpCpSat::Not(B.R[I][One.Value.Turn]));
            for (int32 Side = 0; Side < 4; ++Side)
            {
                const int32 L = M.NewBool();
                const int32 V = Side < 2 ? B.X[I] : B.Y[I];
                const int32 At = Side < 2 ? One.Value.Corner.X : One.Value.Corner.Y;
                if (Side % 2 == 0) M.Linear(FExpr::Var(V), MIN_int32, At - Cut.Slack - 1, {L});
                else M.Linear(FExpr::Var(V), At + Cut.Slack + 1, MAX_int32, {L});
                Away.Add(L);
            }
        }
        M.BoolOr(Away);
    }
    return B;
}
} // namespace McpInterior
