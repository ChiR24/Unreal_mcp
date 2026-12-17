// Copyright (c) 2025 EngineWire Contributors
//
// A bridge's plank (McpPuzzle.h): hinged at A's edge, it stands until its plate drops it, then falls toward B and comes
// to rest on B's near corner (B as high or higher) or with its tip on B's top (B lower), proven in intervals for every
// length and hinge place within the tolerance: its rest pitch walkable, and its overlap past B's edge at least the one
// asked for and short of B's far side. Falling from upright it sweeps the plane above its rest line out to its reach,
// so a platform whose top (a crate's height on it when it has room for one) reaches that line over the plank's span
// would stop it; one below the line does not.

#include "Puzzle/McpPuzzleStrip.h"

namespace McpPuzzle
{
int32 UnderPlank(const FSpec& Spec, int32 A, int32 B, const FGap& G, double Reach, double PitchDeg)
{
    const FStrip Plank = AlongGap(G, 0.0, Reach, 0.5 * Spec.PlankWidthCm);
    const double Slope = FMath::Tan(FMath::DegreesToRadians(PitchDeg)), Hinge = Spec.Platforms[A].Top;
    for (int32 P = 0; P < Spec.Platforms.Num(); ++P)
    {
        const FPlatform& Under = Spec.Platforms[P];
        if (P == A || P == B || !StripsMeet(Footprint(Under), Plank))
        {
            continue;
        }
        double S0 = 0.0, S1 = 0.0;
        ExtentAlong(Under, G, S0, S1);
        S0 = FMath::Clamp(S0, 0.0, Reach), S1 = FMath::Clamp(S1, 0.0, Reach);
        const FVector2D Size = Under.Max - Under.Min;
        const double Top = Under.Top + (FMath::Min(Size.X, Size.Y) >= Spec.CrateCm + 40.0 ? Spec.CrateCm : 0.0);
        if (Top + 1.0 >= Hinge + FMath::Min(S0 * Slope, S1 * Slope))
        {
            return P;
        }
    }
    return -1;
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
    const double DepthB = DepthAlong(Pb, G.Dir);
    Out.bFits = Overlap.Lo >= Spec.MinOverlapCm && Overlap.Hi <= DepthB - 10.0 && FMath::Abs(Out.PitchDeg.Lo) <= Spec.Body.WalkableDeg &&
                FMath::Abs(Out.PitchDeg.Hi) <= Spec.Body.WalkableDeg;
    Out.Why = Out.bFits ? FString() : Overlap.Lo < Spec.MinOverlapCm ? TEXT("the plank may not reach far enough onto the far top")
                                    : Overlap.Hi > DepthB - 10.0 ? TEXT("the plank may reach past the far top")
                                                                 : TEXT("the plank may rest steeper than the body can walk");
    // nothing else may stand in the plank's way as it falls
    const int32 Under = Out.bFits ? UnderPlank(Spec, A, B, G, G.Dist + Overlap.Hi, Out.PitchDeg.Lo) : -1;
    Out.bFits = Out.bFits && Under < 0;
    Out.Why = Under >= 0 ? FString::Printf(TEXT("the plank would come down on %s"), *Spec.Platforms[Under].Name) : Out.Why;
    return Out;
}
} // namespace McpPuzzle
