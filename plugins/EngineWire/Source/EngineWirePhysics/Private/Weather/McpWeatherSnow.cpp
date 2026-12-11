// Copyright (c) 2025 EngineWire Contributors
//
// What falls, laid on the sites (McpWeather.h). Snow: the water equivalent each site catches, at the snow's density;
// then Fearing's stability, by angle of repose. A site steeper than it holds no snow: its snow goes down its fall line
// to the neighbour below it, on the side its face sheds to (down its slope and off in front of it, never back under
// it), that it drops to most steeply: steepest descent over the snow surface, the D8 rule of flow routing, so snow
// slides down a roof and drops off a wall to its foot rather than drifting sideways to whichever site in reach holds
// least. With no such neighbour it falls off the edge straight down onto whatever site lies under it (lost where none
// does). One pass from the highest site down, since every move goes lower. Then neighbouring snow surfaces steeper than the
// angle of repose level out, their excess moved downhill, until none is. Snow moves only between neighbours it can
// reach over the snow: a straight line between them, just above each surface, that no solid crosses (a table top's
// snow does not pour through the table onto the ground under it). Rain: a water film filled by what each site catches
// and emptied by drying, its fill the wetness.

#include "Weather/McpWeather.h"

#include "CollisionQueryParams.h"
#include "Engine/World.h"

namespace McpWeather
{
namespace
{
/** The site nearest where snow falling straight down from Site lands, or -1. */
int32 Below(const UWorld& World, const FGrid& Grid, int32 Site, int32 Channel)
{
    const FSite& From = Grid.Sites[Site];
    FHitResult Hit;
    const FVector Start = From.Pos + From.Normal * 2.0;
    if (!World.LineTraceSingleByChannel(Hit, Start, Start - FVector(0.0, 0.0, 1e6), static_cast<ECollisionChannel>(Channel), FCollisionQueryParams(SCENE_QUERY_STAT(McpWeatherFall), true)))
    {
        return -1;
    }
    int32 Best = -1;
    double BestD = TNumericLimits<double>::Max();
    Grid.Near(Hit.ImpactPoint, [&](int32 I) {
        const double D = FVector::DistSquared(Grid.Sites[I].Pos, Hit.ImpactPoint);
        if (D < BestD && Grid.Sites[I].Pos.Z < From.Pos.Z && FVector::DotProduct(Grid.Sites[I].Normal, Hit.ImpactNormal) > 0.5)
        {
            Best = I, BestD = D;
        }
    });
    return Best;
}
} // namespace

void Accumulate(UWorld& World, const FPrecip& Precip, const FSampling& Sampling, FField& Field)
{
    TArray<FSite>& Sites = Field.Sites;
    const double Water = Precip.RateMmH * Precip.Hours; // mm a level open gauge catches
    if (!Precip.bSnow)
    {
        for (FSite& S : Sites)
        {
            const double Film = FMath::Clamp((Precip.RateMmH * S.Catch - Precip.DryingMmH) * Precip.Hours, 0.0, Precip.FilmMm);
            S.Wetness = Precip.FilmMm > 0.0 ? Film / Precip.FilmMm : 0.0;
        }
        return;
    }
    // mm of water -> cm of snow
    const double PerMm = 0.1 * 1000.0 / FMath::Max(1.0, Precip.SnowDensity);
    for (FSite& S : Sites)
    {
        S.SnowCm = Water * S.Catch * PerMm;
        Field.FallenCm3 += S.SnowCm * S.Area;
    }
    const double Repose = FMath::DegreesToRadians(Precip.ReposeDeg);
    const double CosRepose = FMath::Cos(Repose), TanRepose = FMath::Tan(Repose);
    const FGrid Grid(Sites, 1.25 * Field.Spacing);
    // A pair is neighbours when the line between them, lifted off each surface, crosses no solid: traced once a pair.
    const double Lift = FMath::Clamp(0.05 * Field.Spacing, 0.5, 2.0);
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(McpWeatherSnowPath), true);
    TMap<uint64, bool> Open;
    auto Reach = [&](int32 A, int32 B) {
        const uint64 Key = (uint64(FMath::Min(A, B)) << 32) | uint64(FMath::Max(A, B));
        if (const bool* Known = Open.Find(Key))
        {
            return *Known;
        }
        const FVector From = Sites[A].Pos + Sites[A].Normal * Lift, To = Sites[B].Pos + Sites[B].Normal * Lift;
        return Open.Add(Key, !World.LineTraceTestByChannel(From, To, static_cast<ECollisionChannel>(Sampling.Channel), Query));
    };
    TArray<TArray<int32>> Near;
    Near.SetNum(Sites.Num());
    for (int32 I = 0; I < Sites.Num(); ++I)
    {
        Grid.Near(Sites[I].Pos, [&Near, &Reach, I](int32 J) { if (J != I && Reach(I, J)) { Near[I].Add(J); } });
    }
    auto Steep = [&](int32 I) { return Sites[I].Normal.Z < CosRepose; };
    TArray<int32> Order;
    for (int32 I = 0; I < Sites.Num(); ++I)
    {
        Order.Add(I);
    }
    Order.Sort([&Sites](int32 A, int32 B) { return Sites[A].Pos.Z > Sites[B].Pos.Z; });
    for (const int32 I : Order)
    {
        if (!Steep(I) || Sites[I].SnowCm <= 0.0)
        {
            continue;
        }
        const double Volume = Sites[I].SnowCm * Sites[I].Area;
        const FVector2D Sheds(Sites[I].Normal.X, Sites[I].Normal.Y);   // downhill on a slope; out from a wall
        int32 To = -1;
        double Steepest = 0.0;   // the angle below level from this site to the snow surface it drops to
        for (const int32 J : Near[I])
        {
            const FVector2D Way(Sites[J].Pos.X - Sites[I].Pos.X, Sites[J].Pos.Y - Sites[I].Pos.Y);
            const double Drop = Sites[I].Pos.Z - (Sites[J].Pos.Z + Sites[J].SnowCm);
            if (Sites[J].Pos.Z >= Sites[I].Pos.Z || Drop <= 0.0 || FVector2D::DotProduct(Way, Sheds) < 0.0)
            {
                continue;
            }
            const double Descent = FMath::Atan2(Drop, Way.Size());   // straight down a wall is 90 degrees
            if (To < 0 || Descent > Steepest)
            {
                To = J, Steepest = Descent;
            }
        }
        To = To >= 0 ? To : Below(World, Grid, I, Sampling.Channel);
        Sites[I].SnowCm = 0.0;
        Field.SlidCm3 += Volume;
        if (To >= 0)
        {
            Sites[To].SnowCm += Volume / Sites[To].Area;
        }
        else
        {
            Field.LostCm3 += Volume;
        }
    }
    // level the stable snow: a snow surface steeper than the angle of repose between neighbours sheds its excess
    for (int32 Sweep = 0; Sweep < 200; ++Sweep)
    {
        double Moved = 0.0;
        for (int32 I = 0; I < Sites.Num(); ++I)
        {
            for (const int32 J : Near[I])
            {
                FSite &A = Sites[I], &B = Sites[J];
                const double Run = FVector2D(A.Pos.X - B.Pos.X, A.Pos.Y - B.Pos.Y).Size();
                const double Excess = (A.Pos.Z + A.SnowCm) - (B.Pos.Z + B.SnowCm) - Run * TanRepose;
                if (Steep(I) || Steep(J) || A.SnowCm <= 0.0 || Run < 1.0 || Excess <= 1e-4)
                {
                    continue;
                }
                const double Volume = FMath::Min(A.SnowCm * A.Area, Excess * A.Area * B.Area / (A.Area + B.Area));
                A.SnowCm -= Volume / A.Area;
                B.SnowCm += Volume / B.Area;
                Moved += Volume;
            }
        }
        Field.SlidCm3 += Moved;
        if (Moved <= 1e-6 * FMath::Max(1.0, Field.FallenCm3))
        {
            break;
        }
    }
}
} // namespace McpWeather
