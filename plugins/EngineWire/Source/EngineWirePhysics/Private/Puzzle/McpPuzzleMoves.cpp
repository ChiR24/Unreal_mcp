// Copyright (c) 2025 EngineWire Contributors
//
// Every move of the body between platforms (McpPuzzle.h), and where the elements stand on them. A walk crosses a
// shared edge at most a step high; a crate is shoved over a shared edge onto a level or lower top. A jump leaves A's
// top (the run along the jump's line, A as deep as it reaches); a step jump leaves the top of a crate standing
// CrateEdgeGapCm behind A's edge (the crate's top is its run); a climb leaves the floor in front of a crate for its top.
// Each is proven by JumpOf with the call's takeoff tolerance, and a jump whose lowest arc meets a platform between is
// left unproven (Obstacle). The capsule comes down clear of every near edge of B: across a corner, far enough along the
// diagonal to clear both (JumpOf's inset); across an edge, on the facing span's middle line, which must lie a capsule
// with its margin inside B's sides. A platform's spots for crates lie along its longer side: the free spot, then one
// per plate.

#include "Puzzle/McpPuzzle.h"

namespace McpPuzzle
{
namespace
{
FVector2D MovesAcross(const FPlatform& P) { return (P.Max - P.Min).X >= (P.Max - P.Min).Y ? FVector2D(0.0, 1.0) : FVector2D(1.0, 0.0); }

/** How far inside P's sides the facing span's middle line lies, where a jump across an edge comes down on P. */
double MovesSideRoom(const FPlatform& P, const FGap& G)
{
    const FVector2D Across(-G.Dir.Y, G.Dir.X);
    const double Mid = FVector2D::DotProduct(G.To, Across);
    double Lo = HUGE_VAL, Hi = -HUGE_VAL;
    for (const FVector2D& Corner : {P.Min, P.Max, FVector2D(P.Min.X, P.Max.Y), FVector2D(P.Max.X, P.Min.Y)})
    {
        Lo = FMath::Min(Lo, FVector2D::DotProduct(Corner, Across)), Hi = FMath::Max(Hi, FVector2D::DotProduct(Corner, Across));
    }
    return FMath::Min(Mid - Lo, Hi - Mid);
}
} // namespace

FMoves MovesOf(const FSpec& Spec)
{
    FMoves M;
    const int32 N = M.N = Spec.Platforms.Num();
    const FBody& Body = Spec.Body;
    const double Tol = Spec.TakeoffCm;
    M.Gap.SetNum(N * N), M.Jump.SetNum(N * N), M.Step.SetNum(N * N), M.Walk.Init(false, N * N), M.Push.Init(false, N * N);
    M.Climb.SetNum(N), M.Slots.Init(0, N);
    for (int32 P = 0; P < N; ++P)
    {
        const FVector2D Size = Spec.Platforms[P].Max - Spec.Platforms[P].Min;
        const double Long = FMath::Max(Size.X, Size.Y), Short = FMath::Min(Size.X, Size.Y);
        M.Slots[P] = Short >= Spec.CrateCm + 40.0 ? FMath::FloorToInt32(Long / (Spec.CrateCm + 60.0)) : 0;
        // onto a crate on its free spot from the floor in front of it, the run along the platform's longer side
        M.Climb[P] = JumpOf(Body, 0.0, Spec.CrateCm, FMath::Max(0.0, 0.5 * (Long - Spec.CrateCm) - Body.Radius), Spec.CrateCm, Body.Radius, Tol);
    }
    for (int32 A = 0; A < N; ++A)
    {
        for (int32 B = 0; B < N; ++B)
        {
            if (A == B)
            {
                continue;
            }
            const FPlatform& Pa = Spec.Platforms[A];
            const FPlatform& Pb = Spec.Platforms[B];
            const FGap G = M.Gap[A * N + B] = GapOf(Pa, Pb);
            if (G.Dist < 0.0)
            {
                continue;
            }
            const double Rise = Pb.Top - Pa.Top;
            const bool bSide = G.Facing > 0.0;
            M.Walk[A * N + B] = G.Dist <= 1.0 && bSide && G.Facing >= 2.0 * Body.Radius && FMath::Abs(Rise) <= Body.StepCm;
            M.Push[A * N + B] = G.Dist <= 1.0 && bSide && G.Facing >= Spec.CrateCm + 10.0 && Rise <= 1.0;
            const double Inset = bSide ? 1.0 : 1.0 / FMath::Max(FMath::Min(FMath::Abs(G.Dir.X), FMath::Abs(G.Dir.Y)), 1e-9);
            M.Jump[A * N + B] = JumpOf(Body, G.Dist, Rise, DepthAlong(Pa, G.Dir), DepthAlong(Pb, G.Dir), 0.0, Tol, Inset);
            M.Step[A * N + B] = JumpOf(Body, G.Dist, Rise - Spec.CrateCm, Spec.CrateCm, DepthAlong(Pb, G.Dir), CrateEdgeGapCm, Tol, Inset);
            const double Sides = bSide ? MovesSideRoom(Pb, G) : HUGE_VAL, R = Body.Radius + Body.MarginCm;
            // a platform in the way, too high for the lowest arc, leaves the jump unproven, as does a landing line too
            // near B's side for the capsule; a jump JumpOf already left unproven (too far, too high) keeps that reason
            for (FJump* J : {&M.Jump[A * N + B], &M.Step[A * N + B]})
            {
                const double Floor = Pa.Top + (J == &M.Step[A * N + B] ? Spec.CrateCm : 0.0);
                const bool bProven = J->Reach == EReach::All;
                J->Over = bProven ? Obstacle(Spec, M, A, B, G, *J, Floor) : -1;
                J->Reach = J->Over >= 0 || Sides < R ? EReach::None : J->Reach;
                J->Why = !bProven       ? J->Why
                         : J->Over >= 0 ? FString::Printf(TEXT("its lowest arc does not clear %s"), *Spec.Platforms[J->Over].Name)
                         : Sides < R    ? FString::Printf(TEXT("it comes down %.0f cm inside %s's side, less than the capsule with its margins (%.0f cm)"), Sides, *Pb.Name, R)
                                        : J->Why;
            }
        }
    }
    return M;
}

int32 SlotOf(const FSpec& Spec, int32 Plate)
{
    int32 Slot = 1;
    for (int32 Q = 0; Q < Plate; ++Q)
    {
        Slot += Spec.Plates[Q].Platform == Spec.Plates[Plate].Platform ? 1 : 0;
    }
    return Slot;
}

FVector SlotPoint(const FSpec& Spec, int32 Platform, int32 Slot)
{
    const FPlatform& P = Spec.Platforms[Platform];
    int32 Used = 1;
    for (const FPlate& Q : Spec.Plates)
    {
        Used += Q.Platform == Platform ? 1 : 0;
    }
    const FVector2D Size = P.Max - P.Min, Mid = 0.5 * (P.Min + P.Max);
    const double T = (Slot + 0.5) / Used - 0.5;
    const FVector2D At = Size.X >= Size.Y ? FVector2D(Mid.X + T * Size.X, Mid.Y) : FVector2D(Mid.X, Mid.Y + T * Size.Y);
    return FVector(At.X, At.Y, P.Top);
}

FVector CratePoint(const FSpec& Spec, int32 Crate, int32 Location, bool bPlate)
{
    if (bPlate)
    {
        const FPlate& Q = Spec.Plates[Location];
        return SlotPoint(Spec, Q.Platform, SlotOf(Spec, Location)) + FVector(0.0, 0.0, PlateCm + 0.5 * Spec.CrateCm + 1.0);
    }
    // each crate its own place on a platform's free spot, side by side across it
    const FPlatform& P = Spec.Platforms[Location];
    const FVector2D Side = MovesAcross(P);
    const double Room = 0.5 * FVector2D::DotProduct(P.Max - P.Min, Side) - 0.5 * Spec.CrateCm - 5.0;
    const double Shift = FMath::Clamp((Crate - 0.5 * (Spec.Crates.Num() - 1)) * (Spec.CrateCm + 20.0), -FMath::Max(0.0, Room), FMath::Max(0.0, Room));
    return SlotPoint(Spec, Location, 0) + FVector(Side.X * Shift, Side.Y * Shift, 0.5 * Spec.CrateCm + 1.0);
}

FVector StepSpot(const FSpec& Spec, const FMoves& M, int32 A, int32 B)
{
    const FGap& G = M.G(A, B);
    const FVector2D Edge = G.From - G.Dir * (0.5 * Spec.CrateCm + CrateEdgeGapCm);
    return FVector(Edge.X, Edge.Y, Spec.Platforms[A].Top + 0.5 * Spec.CrateCm + 1.0);
}

TArray<FVector> CrateSpots(const FSpec& Spec, const FMoves& M, int32 Crate, int32 P)
{
    TArray<FVector> Out{CratePoint(Spec, Crate, P, false)};
    for (int32 B = 0; B < M.N && M.Climb[P].Reach == EReach::All; ++B)
    {
        if (B != P && M.Step[P * M.N + B].Reach == EReach::All)
        {
            Out.Add(StepSpot(Spec, M, P, B));
        }
    }
    return Out;
}
} // namespace McpPuzzle
