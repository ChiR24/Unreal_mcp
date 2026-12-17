// Copyright (c) 2025 EngineWire Contributors
//
// What a jump flies over (McpPuzzle.h). In plan, a jump's capsule sweeps a strip along the jump, from behind its
// farthest takeoff point to the far side of the platform it lands on, as wide as the capsule. A platform other than the
// two whose footprint meets that strip between their edges must lie below the lowest arc of the body box (the least
// jump speed under the most gravity, at the proven launch speed) wherever the capsule can be over it, with a crate's
// height on it when it has room for one; a platform the arc does not clear leaves the jump unproven. A gate's wall that
// meets the strip shuts the jump while the gate is shut, as it shuts its own pair. Overlap is the separating axis test
// of two oriented rectangles.

#include "Puzzle/McpPuzzle.h"

namespace McpPuzzle
{
namespace
{
struct FStrip
{
    FVector2D Centre = FVector2D::ZeroVector, Dir = FVector2D(1.0, 0.0);
    double HalfLen = 0.0, HalfWide = 0.0;
};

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

/** The capsule's strip along the jump from S0 to S1 (cm from A's edge). */
FStrip Swept(const FSpec& Spec, const FGap& G, double S0, double S1)
{
    FStrip S;
    S.Dir = G.Dir, S.Centre = G.From + G.Dir * (0.5 * (S0 + S1)), S.HalfLen = 0.5 * (S1 - S0), S.HalfWide = Spec.Body.Radius;
    return S;
}

/** How far along the jump (from A's edge) a platform's footprint begins and ends. */
void Along(const FPlatform& P, const FGap& G, double& Lo, double& Hi)
{
    Lo = HUGE_VAL, Hi = -HUGE_VAL;
    for (const FVector2D& Corner : {P.Min, P.Max, FVector2D(P.Min.X, P.Max.Y), FVector2D(P.Max.X, P.Min.Y)})
    {
        const double S = FVector2D::DotProduct(Corner - G.From, G.Dir);
        Lo = FMath::Min(Lo, S), Hi = FMath::Max(Hi, S);
    }
}
} // namespace

void GateWall(const FSpec& Spec, const FMoves& M, int32 A, int32 B, FVector2D& Centre, FVector2D& Dir, FVector2D& Size)
{
    const FGap& G = M.G(A, B);
    Centre = 0.5 * (G.From + G.To), Dir = G.Dir;
    Size = FVector2D(FMath::Max(20.0, G.Dist), G.Facing > 0.0 ? G.Facing : 2.0 * Spec.Body.Radius + 60.0);
}

int32 Obstacle(const FSpec& Spec, const FMoves& M, int32 A, int32 B, const FGap& G, const FJump& J, double Floor)
{
    const FBody& Body = Spec.Body;
    const double V = J.LaunchSpeed, R = Body.Radius;
    // the lowest arc's feet, Xc cm out from the takeoff point
    auto Feet = [&Body, V](double Xc) { return Body.Jump.Lo * Xc / V - 0.5 * Body.Gravity.Hi * Xc * Xc / (V * V); };
    const FStrip Flight = Swept(Spec, G, 0.0, FMath::Max(G.Dist, 1.0));
    for (int32 P = 0; P < M.N; ++P)
    {
        if (P == A || P == B || !StripsMeet(Footprint(Spec.Platforms[P]), Flight))
        {
            continue;
        }
        double S0 = 0.0, S1 = 0.0;
        Along(Spec.Platforms[P], G, S0, S1);
        S0 = FMath::Max(S0, 0.0), S1 = FMath::Min(S1, G.Dist);
        // the capsule's centre is over P from S0 - R to S1 + R, the takeoff anywhere in the band; the arc is concave,
        // so its least height over that span is at an end
        const double X0 = FMath::Max(0.0, S0 - R + J.Band.Lo), X1 = S1 + R + J.Band.Hi;
        const double Top = Spec.Platforms[P].Top + (M.Slots[P] > 0 ? Spec.CrateCm : 0.0) - Floor + 1.0;
        if (FMath::Min(Feet(X0), Feet(X1)) < Top)
        {
            return P;
        }
    }
    return -1;
}

/** The plank's strip from its hinge at A's edge out to Reach cm along the gap, as wide as the plank. */
static FStrip PlankStrip(const FSpec& Spec, const FGap& G, double Reach)
{
    FStrip S = Swept(Spec, G, 0.0, Reach);
    S.HalfWide = 0.5 * Spec.PlankWidthCm;
    return S;
}

int32 UnderPlank(const FSpec& Spec, int32 A, int32 B, const FGap& G, double Reach)
{
    const FStrip Plank = PlankStrip(Spec, G, Reach);
    for (int32 P = 0; P < Spec.Platforms.Num(); ++P)
    {
        if (P != A && P != B && StripsMeet(Footprint(Spec.Platforms[P]), Plank))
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
    FStrip Wall;
    FVector2D Size;
    GateWall(Spec, M, GA, GB, Wall.Centre, Wall.Dir, Size);
    Wall.HalfLen = 0.5 * Size.X, Wall.HalfWide = 0.5 * Size.Y;
    return StripsMeet(PlankStrip(Spec, M.G(A, B), Reach), Wall);
}

bool Crosses(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, int32 GA, int32 GB)
{
    const FJump& J = bStep ? M.Step[A * M.N + B] : M.Jump[A * M.N + B];
    if (J.Reach != EReach::All || (GA == A && GB == B) || (GA == B && GB == A) || M.G(GA, GB).Dist < 0.0)
    {
        return false;
    }
    const FGap& G = M.G(A, B);
    double Lo = 0.0, Hi = 0.0;
    Along(Spec.Platforms[B], G, Lo, Hi);
    FStrip Wall;
    FVector2D Size;
    GateWall(Spec, M, GA, GB, Wall.Centre, Wall.Dir, Size);
    Wall.HalfLen = 0.5 * Size.X, Wall.HalfWide = 0.5 * Size.Y;
    return StripsMeet(Swept(Spec, G, -(J.Band.Hi + Spec.Body.Radius), Hi), Wall);
}
} // namespace McpPuzzle
