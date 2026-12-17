// Copyright (c) 2025 EngineWire Contributors
//
// What a jump flies over and through (McpPuzzle.h, McpPuzzleStrip.h). In plan, a jump's capsule sweeps a strip along
// the jump, from behind its run-up to beyond where it lands, as wide as the capsule. A platform other than the two
// whose footprint meets that strip between their edges must lie below the lowest arc of the body box (the least jump
// speed under the most gravity, less a step's chord) for as long as the capsule may be over it, with a crate's height
// on it when it has room for one: the earliest the fastest body reaches it and the latest the slowest leaves it
// (McpPuzzleAir.cpp); the arc is concave, so its least height over that while is at an end. A platform the arc does
// not clear leaves the jump unproven. A gate's wall that meets the strip shuts the jump while the gate is shut, as it
// shuts its own pair. A gate's wall fills its pair's gap and spans both platforms' whole extent across it and a capsule
// with its margin beyond each end: a shorter one leaves a hop from the longer platform's overhang around its end. It
// stands from below the lowest top to above the highest any body jumps from the highest top with a crate on it, so it
// stops whatever crosses its footprint in plan, and sinks below the lowest top when open, so it stops nothing then. A
// gate whose wall comes within a capsule with its margin of a third platform is refused (WallMeets): the wall would
// stand in that platform's walks, shoves and landings, which no move of the plan knows to shut with the gate.

#include "Puzzle/McpPuzzleStrip.h"

#include "Puzzle/McpPuzzleAir.h"

namespace McpPuzzle
{
bool StripsMeet(const FStrip& P, const FStrip& Q)
{
    const FVector2D Axes[] = {P.Dir, FVector2D(-P.Dir.Y, P.Dir.X), Q.Dir, FVector2D(-Q.Dir.Y, Q.Dir.X)};
    for (const FVector2D& Axis : Axes)
    {
        auto Reach = [&Axis](const FStrip& S) {
            return S.HalfLen * FMath::Abs(FVector2D::DotProduct(S.Dir, Axis)) + S.HalfWide * FMath::Abs(FVector2D::DotProduct(FVector2D(-S.Dir.Y, S.Dir.X), Axis));
        };
        if (FMath::Abs(FVector2D::DotProduct(Q.Centre - P.Centre, Axis)) > Reach(P) + Reach(Q))
        {
            return false;
        }
    }
    return true;
}

FStrip Footprint(const FPlatform& P)
{
    FStrip S;
    S.Centre = 0.5 * (P.Min + P.Max), S.HalfLen = 0.5 * (P.Max.X - P.Min.X), S.HalfWide = 0.5 * (P.Max.Y - P.Min.Y);
    return S;
}

FStrip SquareAt(const FVector& Where, double Side)
{
    FStrip S;
    S.Centre = FVector2D(Where.X, Where.Y), S.HalfLen = S.HalfWide = 0.5 * Side;
    return S;
}

FStrip AlongGap(const FGap& G, double S0, double S1, double HalfWide)
{
    FStrip S;
    S.Dir = G.Dir, S.Centre = G.From + G.Dir * (0.5 * (S0 + S1)), S.HalfLen = 0.5 * FMath::Abs(S1 - S0), S.HalfWide = HalfWide;
    return S;
}

void ExtentAlong(const FPlatform& P, const FGap& G, double& Lo, double& Hi)
{
    Lo = HUGE_VAL, Hi = -HUGE_VAL;
    for (const FVector2D& Corner : {P.Min, P.Max, FVector2D(P.Min.X, P.Max.Y), FVector2D(P.Max.X, P.Min.Y)})
    {
        const double S = FVector2D::DotProduct(Corner - G.From, G.Dir);
        Lo = FMath::Min(Lo, S), Hi = FMath::Max(Hi, S);
    }
}

void GateWall(const FSpec& Spec, int32 A, int32 B, FVector2D& Centre, FVector2D& Dir, FVector2D& Size)
{
    const FGap G = GapOf(Spec.Platforms[A], Spec.Platforms[B]);
    const FVector2D Across(-G.Dir.Y, G.Dir.X);
    double Lo = HUGE_VAL, Hi = -HUGE_VAL;
    for (const FPlatform* P : {&Spec.Platforms[A], &Spec.Platforms[B]})
    {
        for (const FVector2D& Corner : {P->Min, P->Max, FVector2D(P->Min.X, P->Max.Y), FVector2D(P->Max.X, P->Min.Y)})
        {
            const double S = FVector2D::DotProduct(Corner - G.From, Across);
            Lo = FMath::Min(Lo, S), Hi = FMath::Max(Hi, S);
        }
    }
    const double R = Spec.Body.Radius + Spec.Body.MarginCm;
    Centre = 0.5 * (G.From + G.To) + Across * (0.5 * (Lo + Hi)), Dir = G.Dir;
    Size = FVector2D(FMath::Max(20.0, G.Dist), Hi - Lo + 2.0 * R);
}

void GateSpan(const FSpec& Spec, double& Bottom, double& Top)
{
    Bottom = HUGE_VAL, Top = -HUGE_VAL;
    for (const FPlatform& P : Spec.Platforms)
    {
        Bottom = FMath::Min(Bottom, P.Top), Top = FMath::Max(Top, P.Top);
    }
    const double Apex = (Sqr(FInterval(Spec.Body.Jump.Hi)) / (FInterval(2.0) * FInterval(Spec.Body.Gravity.Lo))).Hi;
    Bottom -= 20.0;
    Top += Spec.CrateCm + Apex + Spec.Body.MarginCm;
}

FStrip WallOf(const FSpec& Spec, int32 GA, int32 GB)
{
    FStrip Wall;
    FVector2D Size;
    GateWall(Spec, GA, GB, Wall.Centre, Wall.Dir, Size);
    Wall.HalfLen = 0.5 * Size.X, Wall.HalfWide = 0.5 * Size.Y;
    return Wall;
}

int32 WallMeets(const FSpec& Spec, int32 A, int32 B)
{
    FStrip Near = WallOf(Spec, A, B);
    const double R = Spec.Body.Radius + Spec.Body.MarginCm;
    Near.HalfLen += R, Near.HalfWide += R;
    for (int32 P = 0; P < Spec.Platforms.Num(); ++P)
    {
        if (P != A && P != B && StripsMeet(Footprint(Spec.Platforms[P]), Near))
        {
            return P;
        }
    }
    return -1;
}

double ArcLowestOver(const FSpec& Spec, const FJump& J, double S0, double S1)
{
    const FAir Air = AirOf(Spec.Body, J.LaunchSpeed, J.bHandsFree);
    const double R = Spec.Body.Radius;
    const double Enter = AirFirstAt(Air, FMath::Max(0.0, S0 - R + J.Takeoff.Lo), J.FlightSeconds);
    const double Leave = AirLastAt(Air, S1 + R + J.Takeoff.Hi, J.FlightSeconds);
    return FMath::Min(AirLowest(Spec.Body, Enter), AirLowest(Spec.Body, Leave));
}

FStrip SweptBy(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep)
{
    const FJump& J = bStep ? M.Step[A * M.N + B] : M.Jump[A * M.N + B];
    const FGap& G = M.G(A, B);
    const double R = Spec.Body.Radius;
    return AlongGap(G, -(J.Takeoff.Hi + (bStep ? 0.0 : J.RunCm) + R), G.Dist + J.Land.Hi + R, R);
}

int32 Obstacle(const FSpec& Spec, const FMoves& M, int32 A, int32 B, const FGap& G, const FJump& J, double Floor)
{
    const FStrip Flight = AlongGap(G, 0.0, FMath::Max(G.Dist, 1.0), Spec.Body.Radius);
    for (int32 P = 0; P < M.N; ++P)
    {
        if (P == A || P == B || !StripsMeet(Footprint(Spec.Platforms[P]), Flight))
        {
            continue;
        }
        // the capsule's centre is over P from S0 - r to S1 + r past A's edge, the takeoff anywhere in its window
        double S0 = 0.0, S1 = 0.0;
        ExtentAlong(Spec.Platforms[P], G, S0, S1);
        const double Top = Spec.Platforms[P].Top + (M.Slots[P] > 0 ? Spec.CrateCm : 0.0) - Floor + 1.0;
        if (ArcLowestOver(Spec, J, FMath::Max(S0, 0.0), FMath::Min(S1, G.Dist)) < Top)
        {
            return P;
        }
    }
    return -1;
}

bool PlankMeetsWall(const FSpec& Spec, const FMoves& M, int32 A, int32 B, double Reach, int32 GA, int32 GB)
{
    if (M.G(GA, GB).Dist < 0.0 || (GA == A && GB == B) || (GA == B && GB == A))
    {
        return false;
    }
    return StripsMeet(AlongGap(M.G(A, B), 0.0, Reach, 0.5 * Spec.PlankWidthCm), WallOf(Spec, GA, GB));
}

bool Crosses(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, int32 GA, int32 GB)
{
    const FJump& J = bStep ? M.Step[A * M.N + B] : M.Jump[A * M.N + B];
    if (J.Reach != EReach::All || (GA == A && GB == B) || (GA == B && GB == A) || M.G(GA, GB).Dist < 0.0)
    {
        return false;
    }
    return StripsMeet(SweptBy(Spec, M, A, B, bStep), WallOf(Spec, GA, GB));
}
} // namespace McpPuzzle
