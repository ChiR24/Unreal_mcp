// Copyright (c) 2025 EngineWire Contributors
//
// A jump between platforms (McpPuzzle.h), proven over the body's box in outward-rounded intervals.
//
// The body leaves the ground with run speed V and jump speed J under gravity g, u cm before B's near edge. Its height
// z(t) = J t - g t^2 / 2 is at or above the far top (Rise above) from a = (J - s)/g to b = (J + s)/g,
// s = sqrt(J^2 - 2 g Rise): a grows with g and falls with J, b the other way round, so their extremes over the box are
// at its corners. A stepped flight is swept in chords that lie up to dz = g dt^2 / 8 below the parabola, so it is
// over the top no earlier than a' (a for Rise + dz) and comes down on it from b' (b for Rise + dz) to b'' (b for
// Rise - FloorGapCm: a walking capsule stands up to that far above its floor, so it may leave that much higher). Where the
// body is horizontally comes from McpPuzzleAir.cpp: at most X+(t), at least X-(t). The capsule (radius r with the
// margin) then
//   clears B's edge rising when X+(a') + r <= u (only when the top is above the chord's start),
//   lands wholly on B when X-(b') - k r >= u, and does not pass B (Depth deep) when X+(b'') + r - Depth <= u,
//   and, on a drop, is wholly past A's edge (Dist behind B's) by the earliest its feet may be down at A's top again,
// and the run-up of V^2 / (2 accel) fits behind the takeoff point. Across an edge k is 1. Across a corner the jump runs
// along the diagonal from A's corner to B's: a point d past B's corner is d cx and d cy inside B's two near edges (cx,
// cy the diagonal's components), so k is 1 / min(cx, cy) and the capsule lands clear of both; before B's corner and
// past A's the nearest point of either is the corner itself, so r along the diagonal clears them. Each bound holds for
// every body of the box at once, so the takeoff points u that meet them all form one band. A jump is proven when, at
// one launch speed, that band is at least twice the takeoff tolerance wide: every takeoff within the tolerance of its
// proven point then works.
// The speed is the one where the band is widest (a scan, then a golden-section search; the band at the speed found
// is evaluated in intervals, so the search only picks the speed and proves nothing). The band is first sought with the
// input free (no input, or any held forward), then with the input held forward to the landing.

#include "Puzzle/McpPuzzleAir.h"

namespace McpPuzzle
{
namespace
{
struct FReachTimes
{
    double Dist = 0.0, Rise = 0.0, Room = 0.0, DepthB = 0.0, Near = 0.0;
    double Up = 0.0, Early = 0.0, Late = 0.0; // a', b', b'' over the box
    double Inset = 1.0;                        // k: how many r past B's near edge the centre comes down
    double Back = -1.0;                        // a drop: the earliest the feet may be down at A's top again (-1: B's first)
    bool bClear = false;                       // the top is above the chord's start: B's edge must be cleared rising
};

/** The latest rising crossing and the earliest and latest landing on a top Rise above, over the box's corners. */
bool ReachCross(const FBody& Body, double Rise, double& RiseHi, double& LandLo, double& LandHi)
{
    RiseHi = -HUGE_VAL, LandLo = HUGE_VAL, LandHi = -HUGE_VAL;
    for (const double J : {Body.Jump.Lo, Body.Jump.Hi})
    {
        for (const double G : {Body.Gravity.Lo, Body.Gravity.Hi})
        {
            const FInterval Disc = Sqr(FInterval(J)) - FInterval(2.0) * FInterval(G) * FInterval(Rise);
            if (Disc.Lo < 0.0)
            {
                return false;
            }
            const FInterval S = Sqrt(Disc);
            RiseHi = FMath::Max(RiseHi, ((FInterval(J) - S) / FInterval(G)).Hi);
            LandLo = FMath::Min(LandLo, ((FInterval(J) + S) / FInterval(G)).Lo);
            LandHi = FMath::Max(LandHi, ((FInterval(J) + S) / FInterval(G)).Hi);
        }
    }
    return true;
}

/** The band of takeoff points u (cm before B's near edge) that work for every body at launch speed V. */
FInterval ReachBand(const FBody& Body, const FReachTimes& In, double V, bool bHandsFree)
{
    const FInterval R = FInterval(Body.Radius) + FInterval(Body.MarginCm);
    const FAir Air = AirOf(Body, V, bHandsFree);
    double Lo = FMath::Max((FInterval(In.Dist) + FInterval(In.Near)).Hi, (FInterval(AirMost(Air, In.Late)) - FInterval(In.DepthB) + R).Hi);
    Lo = In.bClear ? FMath::Max(Lo, (FInterval(AirMost(Air, In.Up)) + R).Hi) : Lo;
    const FInterval RunUp = Sqr(FInterval(V)) / (FInterval(2.0) * FInterval(Body.Accel.Lo));
    double Hi = FMath::Min((FInterval(In.Dist) + FInterval(In.Near) + FInterval(In.Room) - RunUp).Lo, (FInterval(AirLeast(Air, In.Early)) - R * FInterval(In.Inset)).Lo);
    // a drop: by the time the feet may be down at A's top again, the whole capsule is past A's edge
    Hi = In.Back >= 0.0 ? FMath::Min(Hi, (FInterval(AirLeast(Air, In.Back)) - R + FInterval(In.Dist)).Lo) : Hi;
    return FInterval(Lo, Hi);
}

/** The launch speed in [VLo, VHi] where the band is widest. */
double ReachSpeed(const FBody& Body, const FReachTimes& In, double VLo, double VHi, bool bHandsFree)
{
    auto Width = [&Body, &In, bHandsFree](double V) { const FInterval U = ReachBand(Body, In, V, bHandsFree); return U.Hi - U.Lo; };
    constexpr int32 Scan = 64;
    int32 Best = 0;
    double BestWidth = -HUGE_VAL;
    for (int32 I = 0; I <= Scan; ++I)
    {
        const double W = Width(FMath::Lerp(VLo, VHi, double(I) / Scan));
        Best = W > BestWidth ? I : Best, BestWidth = FMath::Max(W, BestWidth);
    }
    double Lo = FMath::Lerp(VLo, VHi, double(FMath::Max(0, Best - 1)) / Scan), Hi = FMath::Lerp(VLo, VHi, double(FMath::Min(Scan, Best + 1)) / Scan);
    const double Golden = 0.5 * (FMath::Sqrt(5.0) - 1.0);
    for (int32 I = 0; I < 40; ++I)
    {
        const double M1 = Hi - Golden * (Hi - Lo), M2 = Lo + Golden * (Hi - Lo);
        const bool bRight = Width(M1) < Width(M2);
        (bRight ? Lo : Hi) = bRight ? M1 : M2;
    }
    const double Mid = 0.5 * (Lo + Hi);
    return Width(Mid) >= BestWidth ? Mid : FMath::Lerp(VLo, VHi, double(Best) / Scan);
}

/** Some: the jump is proven for the strongest body of the box (the most jump, run speed and acceleration, the least
 *  gravity); None when not, or when the box is that one body. */
EReach ReachSome(const FBody& Body, const FReachTimes& In, double Tol)
{
    FBody Strong = Body;
    Strong.Jump = FInterval(Body.Jump.Hi), Strong.Gravity = FInterval(Body.Gravity.Lo), Strong.Speed = FInterval(Body.Speed.Hi), Strong.Accel = FInterval(Body.Accel.Hi);
    const bool bPoint = Body.Jump.Lo == Body.Jump.Hi && Body.Gravity.Lo == Body.Gravity.Hi && Body.Speed.Lo == Body.Speed.Hi && Body.Accel.Lo == Body.Accel.Hi;
    return !bPoint && JumpOf(Strong, In.Dist, In.Rise, In.Room, In.DepthB, In.Near, Tol, In.Inset).Reach == EReach::All ? EReach::Some : EReach::None;
}
} // namespace

double DepthAlong(const FPlatform& P, const FVector2D& Dir)
{
    const FVector2D Size = P.Max - P.Min;
    return FMath::Abs(Dir.X) > 0.99 ? Size.X : FMath::Abs(Dir.Y) > 0.99 ? Size.Y : FMath::Min(Size.X, Size.Y);
}

FGap GapOf(const FPlatform& A, const FPlatform& B)
{
    FGap Out;
    const double Dx = B.Min.X >= A.Max.X ? B.Min.X - A.Max.X : A.Min.X >= B.Max.X ? A.Min.X - B.Max.X : -1.0;
    const double Dy = B.Min.Y >= A.Max.Y ? B.Min.Y - A.Max.Y : A.Min.Y >= B.Max.Y ? A.Min.Y - B.Max.Y : -1.0;
    const double Sx = B.Min.X >= A.Max.X ? 1.0 : -1.0, Sy = B.Min.Y >= A.Max.Y ? 1.0 : -1.0;
    const double YLo = FMath::Max(A.Min.Y, B.Min.Y), YHi = FMath::Min(A.Max.Y, B.Max.Y);
    const double XLo = FMath::Max(A.Min.X, B.Min.X), XHi = FMath::Min(A.Max.X, B.Max.X);
    if (Dx >= 0.0 && Dy < 0.0 && YHi >= YLo)
    {
        Out.From = FVector2D(Sx > 0.0 ? A.Max.X : A.Min.X, 0.5 * (YLo + YHi)), Out.To = FVector2D(Sx > 0.0 ? B.Min.X : B.Max.X, 0.5 * (YLo + YHi));
        Out.Dir = FVector2D(Sx, 0.0), Out.Dist = Dx, Out.Facing = YHi - YLo;
    }
    else if (Dy >= 0.0 && Dx < 0.0 && XHi >= XLo)
    {
        Out.From = FVector2D(0.5 * (XLo + XHi), Sy > 0.0 ? A.Max.Y : A.Min.Y), Out.To = FVector2D(0.5 * (XLo + XHi), Sy > 0.0 ? B.Min.Y : B.Max.Y);
        Out.Dir = FVector2D(0.0, Sy), Out.Dist = Dy, Out.Facing = XHi - XLo;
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

FJump JumpOf(const FBody& Body, double Dist, double Rise, double Room, double DepthB, double Near, double Tol, double Inset)
{
    FJump Out;
    const double R = Body.Radius + Body.MarginCm;
    Out.Need = Dist + Inset * R;
    FReachTimes In;
    In.Dist = Dist, In.Rise = Rise, In.Room = Room, In.DepthB = DepthB, In.Near = Near, In.Inset = Inset;
    const double Dz = (FInterval(Body.Gravity.Hi) * Sqr(FInterval(Body.StepSeconds)) / FInterval(8.0)).Hi;
    const double Lifted = McpValidated::Up(Rise + Dz);
    double Unused = 0.0;
    In.bClear = Lifted > 0.0;
    if (!ReachCross(Body, Lifted, In.Up, In.Early, Unused) || !ReachCross(Body, McpValidated::Down(Rise - FloorGapCm), Unused, Unused, In.Late))
    {
        Out.Why = FString::Printf(TEXT("the weakest jump of the box peaks %.1f cm up, below the far top (%.1f cm up, with a step's chord)"),
                                  Body.Jump.Lo * Body.Jump.Lo / (2.0 * Body.Gravity.Hi), Lifted);
        Out.Reach = ReachSome(Body, In, Tol);
        return Out;
    }
    if (Rise <= Dz)
    {
        ReachCross(Body, Dz, Unused, In.Back, Unused);
    }
    double Fall = 0.0;
    for (const double J : {Body.Jump.Lo, Body.Jump.Hi})
    {
        for (const double G : {Body.Gravity.Lo, Body.Gravity.Hi})
        {
            Fall = FMath::Max(Fall, (Sqr(FInterval(J)) - FInterval(2.0) * FInterval(G) * FInterval(Rise)).Hi);
        }
    }
    const double VLo = FMath::Max(Body.BoostBelow, 1.0), VHi = Body.Speed.Lo;
    const FString Narrow = Inset > 1.0 ? FString::Printf(TEXT("the far top (%.0f cm along the jump) has no room for the capsule with its margins clear of both edges at its near corner"), DepthB)
                                       : FString::Printf(TEXT("the far top (%.0f cm) is narrower than the capsule with its margins (%.0f cm)"), DepthB, 2.0 * R);
    Out.Why = Fall > Body.Terminal * Body.Terminal ? FString::Printf(TEXT("the fall reaches the terminal speed (%.0f cm/s) before it lands"), Body.Terminal)
              : DepthB < (1.0 + Inset) * R         ? Narrow
              : VHi <= VLo ? FString::Printf(TEXT("the run speed (%.0f cm/s) is below the air control boost threshold (%.0f cm/s)"), VHi, VLo) : FString();
    double Widest = -HUGE_VAL, WidestAt = 0.0;
    // first hands-free, then with the input held forward (no other pass when air control gives the input no push)
    for (int32 Pass = 0; Pass < (Body.AirControl > 0.0 ? 2 : 1) && Out.Why.IsEmpty(); ++Pass)
    {
        const bool bHandsFree = Pass == 0;
        const double V = ReachSpeed(Body, In, VLo, VHi, bHandsFree);
        const FInterval U = ReachBand(Body, In, V, bHandsFree);
        const double End = (FInterval(U.Lo) + FInterval(2.0 * Tol)).Hi;
        if (End > U.Hi)
        {
            WidestAt = U.Hi - U.Lo > Widest ? V : WidestAt, Widest = FMath::Max(Widest, U.Hi - U.Lo);
            continue;
        }
        const FAir Air = AirOf(Body, V, bHandsFree);
        Out.Reach = EReach::All, Out.bHandsFree = Air.bHandsFree, Out.LaunchSpeed = V;
        Out.Band = FInterval(U.Lo - Dist, U.Hi - Dist);
        Out.Takeoff = FInterval(U.Lo - Dist, End - Dist), Out.BackCm = U.Lo + Tol - Dist;
        Out.Land = FInterval(McpValidated::Down(AirLeast(Air, In.Early) - End), McpValidated::Up(AirMost(Air, In.Late) - U.Lo));
        Out.RunCm = McpValidated::Up(V * V / (2.0 * Body.Accel.Lo), 4), Out.FlightSeconds = In.Late;
        return Out;
    }
    Out.Why = !Out.Why.IsEmpty() ? Out.Why
              : Widest < 0.0     ? FString::Printf(TEXT("no launch speed works for the whole box: the best (%.0f cm/s) falls %.1f cm short"), WidestAt, -Widest)
                                 : FString::Printf(TEXT("the widest takeoff band (%.1f cm, at %.0f cm/s) is narrower than twice the takeoff tolerance"), Widest, WidestAt);
    Out.Reach = ReachSome(Body, In, Tol);
    return Out;
}
} // namespace McpPuzzle
