// Copyright (c) 2025 EngineWire Contributors
//
// What the body can do between platforms (McpPuzzle.h), proven over the body's box in outward-rounded intervals.
//
// A jump leaves the ground u from B's near edge with run speed V and jump speed J under gravity g. Its height
// z(t) = J t - g t^2 / 2 is at or above the far top (Rise above) from (J - s)/g to (J + s)/g, s = sqrt(J^2 - 2 g Rise),
// so it covers V a while still below the top and V b before it falls below it again, a = (J - s)/g, b = (J + s)/g.
// The capsule (radius r, with the margin kept clear) clears B's edge rising when V a <= u - r, lands wholly on B when V b >= u + r, and does not
// pass B (Depth deep) when V b <= u + Depth - r. a grows with g and b shrinks with it (db/dg = -(J + s)^2 / (2 s g^2));
// both are monotone in J, so their extremes over the box are at its corners, each corner computed in intervals. One
// speed serves every body: V* = max(2r / (b - a), (Dist + r) / b) at their least, reached by a run of V*^2 / (2 accel)
// behind the takeoff point; one takeoff band [max(Dist, V* a + r, V* b - Depth + r), min(Dist + Room - run, V* b - r)]
// with a and b at their worst serves them all, so a jump is proven when that band is not empty.

#include "Puzzle/McpPuzzle.h"

namespace McpPuzzle
{
namespace
{
struct FArc
{
    bool bOk = false;
    FInterval Q, R;
};

FArc ArcOf(double J, double G, double V, double Rise)
{
    FArc Out;
    const FInterval Disc = Sqr(FInterval(J)) - FInterval(2.0) * FInterval(G) * FInterval(Rise);
    if (Disc.Lo < 0.0)
    {
        return Out;
    }
    const FInterval S = Sqrt(Disc), Over = FInterval(V) / FInterval(G);
    Out.bOk = true;
    Out.Q = Over * (FInterval(J) - S);
    Out.R = Over * (FInterval(J) + S);
    return Out;
}

double Depth(const FPlatform& P, const FVector2D& Dir)
{
    const FVector2D Size = P.Max - P.Min;
    return FMath::Abs(Dir.X) > 0.99 ? Size.X : FMath::Abs(Dir.Y) > 0.99 ? Size.Y : FMath::Min(Size.X, Size.Y);
}

/** The span [Lo, Hi] two intervals of a line share. */
bool Shared(double ALo, double AHi, double BLo, double BHi, double& Lo, double& Hi)
{
    Lo = FMath::Max(ALo, BLo), Hi = FMath::Min(AHi, BHi);
    return Hi >= Lo;
}
} // namespace

FGap GapOf(const FPlatform& A, const FPlatform& B)
{
    FGap Out;
    const double Dx = B.Min.X >= A.Max.X ? B.Min.X - A.Max.X : A.Min.X >= B.Max.X ? A.Min.X - B.Max.X : -1.0;
    const double Dy = B.Min.Y >= A.Max.Y ? B.Min.Y - A.Max.Y : A.Min.Y >= B.Max.Y ? A.Min.Y - B.Max.Y : -1.0;
    const double Sx = B.Min.X >= A.Max.X ? 1.0 : -1.0, Sy = B.Min.Y >= A.Max.Y ? 1.0 : -1.0;
    double Lo = 0.0, Hi = 0.0;
    if (Dx >= 0.0 && Dy < 0.0 && Shared(A.Min.Y, A.Max.Y, B.Min.Y, B.Max.Y, Lo, Hi))
    {
        const double Mid = 0.5 * (Lo + Hi);
        Out.From = FVector2D(Sx > 0.0 ? A.Max.X : A.Min.X, Mid), Out.To = FVector2D(Sx > 0.0 ? B.Min.X : B.Max.X, Mid);
        Out.Dir = FVector2D(Sx, 0.0), Out.Dist = Dx, Out.Facing = Hi - Lo;
    }
    else if (Dy >= 0.0 && Dx < 0.0 && Shared(A.Min.X, A.Max.X, B.Min.X, B.Max.X, Lo, Hi))
    {
        const double Mid = 0.5 * (Lo + Hi);
        Out.From = FVector2D(Mid, Sy > 0.0 ? A.Max.Y : A.Min.Y), Out.To = FVector2D(Mid, Sy > 0.0 ? B.Min.Y : B.Max.Y);
        Out.Dir = FVector2D(0.0, Sy), Out.Dist = Dy, Out.Facing = Hi - Lo;
    }
    else if (Dx >= 0.0 && Dy >= 0.0)
    {
        // corner to corner
        Out.From = FVector2D(Sx > 0.0 ? A.Max.X : A.Min.X, Sy > 0.0 ? A.Max.Y : A.Min.Y);
        Out.To = FVector2D(Sx > 0.0 ? B.Min.X : B.Max.X, Sy > 0.0 ? B.Min.Y : B.Max.Y);
        Out.Dist = (Out.To - Out.From).Size();
        Out.Dir = Out.Dist > 0.0 ? (Out.To - Out.From) / Out.Dist : FVector2D(Sx, Sy).GetSafeNormal();
    }
    else
    {
        Out.Dist = -1.0; // the footprints overlap: one platform over the other, no move between them
    }
    return Out;
}

FJump JumpOf(const FBody& Body, double Dist, double Rise, double Room, double DepthB)
{
    FJump Out;
    const double R = Body.Radius + Body.MarginCm;
    Out.Need = Dist + R;
    double ALo = HUGE_VAL, AHi = -HUGE_VAL, BLo = HUGE_VAL, BHi = -HUGE_VAL;
    bool bAll = true, bSome = false;
    for (const double J : {Body.Jump.Lo, Body.Jump.Hi})
    {
        for (const double G : {Body.Gravity.Lo, Body.Gravity.Hi})
        {
            const FArc Arc = ArcOf(J, G, 1.0, Rise);
            bAll &= Arc.bOk, bSome |= Arc.bOk && Arc.R.Hi * Body.Speed.Hi >= Dist + R;
            ALo = Arc.bOk ? FMath::Min(ALo, Arc.Q.Lo) : ALo, AHi = Arc.bOk ? FMath::Max(AHi, Arc.Q.Hi) : AHi;
            BLo = Arc.bOk ? FMath::Min(BLo, Arc.R.Lo) : BLo, BHi = Arc.bOk ? FMath::Max(BHi, Arc.R.Hi) : BHi;
        }
    }
    if (!bAll || BLo - AHi <= 0.0)
    {
        Out.Reach = bSome ? EReach::Some : EReach::None;
        return Out;
    }
    const FInterval V = Hull(FInterval(2.0 * R) / (FInterval(BLo) - FInterval(AHi)), FInterval(Dist + R) / FInterval(BLo));
    const double Speed = V.Hi;
    const double Run = McpValidated::Up(Speed * Speed / (2.0 * Body.Accel.Lo), 4);
    const FInterval Va = FInterval(Speed) * FInterval(AHi), VbLo = FInterval(Speed) * FInterval(BLo), VbHi = FInterval(Speed) * FInterval(BHi);
    const double Lo = FMath::Max3(Dist, Va.Hi + R, VbHi.Hi - DepthB + R);
    const double Hi = FMath::Min(Dist + Room - Run, VbLo.Lo - R);
    Out.LaunchSpeed = Speed;
    Out.Band = FInterval(Lo - Dist, Hi - Dist);
    Out.BackCm = 0.5 * (Lo + Hi) - Dist;
    Out.Reach = Speed <= Body.Speed.Lo && Lo <= Hi ? EReach::All : bSome ? EReach::Some : EReach::None;
    return Out;
}

FBridgeFit BridgeOf(const FSpec& Spec, int32 A, int32 B, double Length)
{
    FBridgeFit Out;
    const FPlatform& Pa = Spec.Platforms[A];
    const FPlatform& Pb = Spec.Platforms[B];
    const FGap G = GapOf(Pa, Pb);
    const double Delta = Pb.Top - Pa.Top, Tol = Spec.ToleranceCm;
    if (G.Dist <= 0.0 || G.Facing < Spec.PlankWidthCm + 20.0)
    {
        Out.Why = G.Dist <= 0.0 ? TEXT("no gap to bridge") : TEXT("the facing edges are narrower than the plank");
        return Out;
    }
    const FInterval D(FMath::Max(1.0, G.Dist - Tol), G.Dist + Tol), Dz(Delta);
    if (Length <= 0.0)
    {
        const double Span = G.Dist + Spec.MinOverlapCm + 2.0 * Tol + 20.0;
        Length = FMath::Sqrt(FMath::Square(Span) + FMath::Square(Delta));
    }
    const FInterval L(Length - Tol, Length + Tol);
    FInterval Pitch, Overlap;
    if (Delta >= 0.0)
    {
        // it falls from upright onto B's near corner: at rest along the line from the hinge to the corner
        Pitch = McpValidated::Atan(Dz / D);
        Overlap = L - Sqrt(Sqr(D) + Sqr(Dz));
    }
    else
    {
        // it falls below level until its tip meets B's top: sin(pitch) = Delta / L, the tip Sqrt(L^2 - Delta^2) out
        if (L.Lo <= -Delta)
        {
            Out.Why = TEXT("the plank is shorter than the drop");
            return Out;
        }
        const double S0 = Delta / L.Lo, S1 = Delta / L.Hi;
        Pitch = FInterval(McpValidated::Down(std::asin(FMath::Min(S0, S1)), 4), McpValidated::Up(std::asin(FMath::Max(S0, S1)), 4));
        Overlap = Sqrt(Sqr(L) - Sqr(Dz)) - D;
    }
    Out.PitchDeg = Pitch * FInterval(McpValidated::Down(180.0 / PI), McpValidated::Up(180.0 / PI));
    Out.Overlap = Overlap;
    Out.Length = Length;
    Out.Hinge = FVector(G.From.X, G.From.Y, Pa.Top);
    Out.YawDeg = FMath::RadiansToDegrees(FMath::Atan2(G.Dir.Y, G.Dir.X));
    const double DepthB = Depth(Pb, G.Dir);
    Out.bFits = Overlap.Lo >= Spec.MinOverlapCm && Overlap.Hi <= DepthB - 10.0 && FMath::Abs(Out.PitchDeg.Lo) <= Spec.Body.WalkableDeg &&
                FMath::Abs(Out.PitchDeg.Hi) <= Spec.Body.WalkableDeg;
    Out.Why = Out.bFits ? FString() : Overlap.Lo < Spec.MinOverlapCm ? TEXT("the plank may not reach far enough onto the far top")
                                    : Overlap.Hi > DepthB - 10.0 ? TEXT("the plank may reach past the far top")
                                                                 : TEXT("the plank may rest steeper than the body can walk");
    // nothing else may lie in the plank's way as it falls
    const int32 Under = Out.bFits ? UnderPlank(Spec, A, B, G, G.Dist + Overlap.Hi) : -1;
    Out.bFits = Out.bFits && Under < 0;
    Out.Why = Under >= 0 ? FString::Printf(TEXT("the plank would come down on %s"), *Spec.Platforms[Under].Name) : Out.Why;
    return Out;
}

FMoves MovesOf(const FSpec& Spec)
{
    FMoves M;
    const int32 N = M.N = Spec.Platforms.Num();
    const FBody& Body = Spec.Body;
    M.Gap.SetNum(N * N), M.Jump.SetNum(N * N), M.Step.SetNum(N * N), M.Walk.Init(false, N * N), M.Push.Init(false, N * N);
    M.Climb.SetNum(N), M.Slots.Init(0, N);
    for (int32 P = 0; P < N; ++P)
    {
        const FVector2D Size = Spec.Platforms[P].Max - Spec.Platforms[P].Min;
        const double Long = FMath::Max(Size.X, Size.Y), Short = FMath::Min(Size.X, Size.Y);
        M.Slots[P] = Short >= Spec.CrateCm + 40.0 ? FMath::FloorToInt32(Long / (Spec.CrateCm + 60.0)) : 0;
        // onto a crate from the floor around it, the run along the platform's longer side
        M.Climb[P] = JumpOf(Body, 0.0, Spec.CrateCm, FMath::Max(0.0, Long - Spec.CrateCm) * 0.5, Spec.CrateCm);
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
            M.Jump[A * N + B] = JumpOf(Body, G.Dist, Rise, Depth(Pa, G.Dir), Depth(Pb, G.Dir));
            // from a crate's top flush with A's edge: the run is the crate's top
            M.Step[A * N + B] = JumpOf(Body, G.Dist, Rise - Spec.CrateCm, Spec.CrateCm, Depth(Pb, G.Dir));
            // a platform in the way, too high for the lowest arc, leaves the jump unproven
            for (FJump* J : {&M.Jump[A * N + B], &M.Step[A * N + B]})
            {
                J->Over = J->Reach == EReach::All ? Obstacle(Spec, M, A, B, G, *J, Pa.Top + (J == &M.Step[A * N + B] ? Spec.CrateCm : 0.0)) : -1;
                J->Reach = J->Over >= 0 ? EReach::None : J->Reach;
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
} // namespace McpPuzzle
