// Copyright (c) 2025 EngineWire Contributors
//
// The elements on a jump's own platforms that stand in its way (McpPuzzle.h). A crate is a block CrateCm on a side: it
// is in the way anywhere on the run-up behind the takeoff window, between it and A's edge, or where the capsule may
// come down on B; between B's near edge and there, it is in the way when the lowest arc over it (ArcLowestOver, as a
// platform under a jump is judged) passes below its top. A plate's pad is low enough to run over, so only where the
// body takes off (it would leave from the pad's top) or lands (it would come down on it), and under the crate a step
// jump stands on. A bridge's plank stands upright at its edge until its plate drops it: anywhere the jump sweeps in
// plan. A crate's place on its platform is the free spot, or the edge it was stepped from (CrateSpots), so a crate
// there is in the way when any of those is.

#include "Puzzle/McpPuzzleStrip.h"

namespace McpPuzzle
{
namespace
{
const FJump& ZoneJump(const FMoves& M, int32 A, int32 B, bool bStep) { return bStep ? M.Step[A * M.N + B] : M.Jump[A * M.N + B]; }

FStrip ZoneLanding(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep)
{
    const FJump& J = ZoneJump(M, A, B, bStep);
    const FGap& G = M.G(A, B);
    const double R = Spec.Body.Radius;
    return AlongGap(G, G.Dist + J.Land.Lo - R, G.Dist + J.Land.Hi + R, R);
}
} // namespace

bool CrateInWay(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, const FVector& Where)
{
    const FJump& J = ZoneJump(M, A, B, bStep);
    if (J.Reach != EReach::All)
    {
        return false;
    }
    const FStrip Crate = SquareAt(Where, Spec.CrateCm);
    const FGap& G = M.G(A, B);
    const double R = Spec.Body.Radius;
    const bool bOnRun = !bStep && StripsMeet(Crate, AlongGap(G, -(J.Takeoff.Hi + J.RunCm + R), 0.0, R));
    if (bOnRun || StripsMeet(Crate, ZoneLanding(Spec, M, A, B, bStep)))
    {
        return true;
    }
    // over B before it comes down: the capsule's centre over the crate's span along the jump, its feet above the top
    if (!StripsMeet(Crate, AlongGap(G, G.Dist, G.Dist + J.Land.Lo - R, R)))
    {
        return false;
    }
    FPlatform Block;
    Block.Min = FVector2D(Where.X, Where.Y) - FVector2D(0.5 * Spec.CrateCm), Block.Max = FVector2D(Where.X, Where.Y) + FVector2D(0.5 * Spec.CrateCm);
    double S0 = 0.0, S1 = 0.0;
    ExtentAlong(Block, G, S0, S1);
    const double Floor = Spec.Platforms[A].Top + (bStep ? Spec.CrateCm : 0.0);
    return ArcLowestOver(Spec, J, S0, S1) < Where.Z + 0.5 * Spec.CrateCm - Floor + 1.0;
}

bool PadInWay(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, const FVector& Where)
{
    const FJump& J = ZoneJump(M, A, B, bStep);
    if (J.Reach != EReach::All)
    {
        return false;
    }
    const FStrip Pad = SquareAt(Where, PadSide(Spec));
    const double R = Spec.Body.Radius;
    const bool bUnder = bStep ? StripsMeet(Pad, SquareAt(StepSpot(Spec, M, A, B), Spec.CrateCm))
                              : StripsMeet(Pad, AlongGap(M.G(A, B), -(J.Takeoff.Hi + R), -(J.Takeoff.Lo - R), R));
    return bUnder || StripsMeet(Pad, ZoneLanding(Spec, M, A, B, bStep));
}

bool CrateBlocks(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, int32 C, int32 L)
{
    const int32 P = L >= 0 ? L : Spec.Plates[-1 - L].Platform;
    if (P != A && P != B)
    {
        return false;
    }
    const TArray<FVector> Spots = L >= 0 ? CrateSpots(Spec, M, C, L) : TArray<FVector>{CratePoint(Spec, C, -1 - L, true)};
    return Spots.ContainsByPredicate([&](const FVector& Where) { return CrateInWay(Spec, M, A, B, bStep, Where); });
}

bool PadBlocks(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep)
{
    for (int32 Q = 0; Q < Spec.Plates.Num(); ++Q)
    {
        if (PadInWay(Spec, M, A, B, bStep, SlotPoint(Spec, Spec.Plates[Q].Platform, SlotOf(Spec, Q)) + FVector(0.0, 0.0, PlateCm)))
        {
            return true;
        }
    }
    return false;
}

bool PlankInWay(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, int32 BA, int32 BB, double Length)
{
    const FGap& H = M.G(BA, BB);
    if (ZoneJump(M, A, B, bStep).Reach != EReach::All || H.Dist <= 0.0)
    {
        return false;
    }
    const double Lean = Length * FMath::Cos(FMath::DegreesToRadians(PlankUprightDeg));
    return StripsMeet(AlongGap(H, -Spec.PlankCm, Lean + Spec.PlankCm, 0.5 * Spec.PlankWidthCm), SweptBy(Spec, M, A, B, bStep));
}
} // namespace McpPuzzle
