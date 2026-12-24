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
// and emptied by drying, its fill the wetness. The neighbour paths are traced while the game thread waits for them, as
// the sky test is, and the paths and the settling both answer to the request's deadline: snow that could not be routed
// or settled in time is not laid (WEATHER_TIMEOUT).

#include "Weather/McpWeather.h"

#include "Async/ParallelFor.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "HAL/ThreadSafeCounter.h"
#include "McpPhysicsLatent.h"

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

/** The neighbours each site's snow can reach: those within the grid's radius that a straight line, lifted off each
 *  surface, joins with no solid between. Each pair is traced once, from the lower index, in parallel while the game
 *  thread waits; the lists keep the grid's order. False when Deadline passed before every site's paths were traced. */
bool SnowPaths(const UWorld& World, const FGrid& Grid, double Lift, int32 Channel, const McpPhysicsLatent::FDeadline& Deadline, TArray<TArray<int32>>& Near,
               int32& Traced)
{
    const TArray<FSite>& Sites = Grid.Sites;
    TArray<TArray<TPair<int32, bool>>> Ahead;
    Ahead.SetNum(Sites.Num());
    FThreadSafeCounter Late(0);
    ParallelFor(Sites.Num(), [&](int32 I) {
        if (Deadline.Passed())
        {
            Late.Increment();
            return;
        }
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(McpWeatherSnowPath), true);
        Grid.Near(Sites[I].Pos, [&](int32 J) {
            if (J > I)
            {
                const FVector From = Sites[I].Pos + Sites[I].Normal * Lift, To = Sites[J].Pos + Sites[J].Normal * Lift;
                Ahead[I].Add(TPair<int32, bool>(J, !World.LineTraceTestByChannel(From, To, static_cast<ECollisionChannel>(Channel), Query)));
            }
        });
    });
    Traced = Sites.Num() - Late.GetValue();
    if (Late.GetValue() > 0)
    {
        return false;
    }
    TMap<uint64, bool> Open;
    for (int32 I = 0; I < Sites.Num(); ++I)
    {
        for (const TPair<int32, bool>& Pair : Ahead[I])
        {
            Open.Add((uint64(I) << 32) | uint64(Pair.Key), Pair.Value);
        }
    }
    Near.SetNum(Sites.Num());
    for (int32 I = 0; I < Sites.Num(); ++I)
    {
        Grid.Near(Sites[I].Pos, [&Near, &Open, I](int32 J) {
            if (J != I && Open.FindRef((uint64(FMath::Min(I, J)) << 32) | uint64(FMath::Max(I, J))))
            {
                Near[I].Add(J);
            }
        });
    }
    return true;
}
} // namespace

bool Accumulate(UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const McpPhysicsLatent::FDeadline& Deadline, FField& Field, FString& Why)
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
        return true;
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
    TArray<TArray<int32>> Near;
    int32 Traced = 0;
    if (!SnowPaths(World, Grid, FMath::Clamp(0.05 * Field.Spacing, 0.5, 2.0), Sampling.Channel, Deadline, Near, Traced))
    {
        Why = FString::Printf(TEXT("budgetSeconds (%g s) ran out with the snow's paths between neighbouring sites traced from %d of the %d sites, so no snow was laid: raise budgetSeconds, or lower maxSites or rays"),
                              Sampling.BudgetSeconds, Traced, Sites.Num());
        return false;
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
    Field.bSettled = false;
    for (int32 Sweep = 0; Sweep < 200 && !Field.bSettled; ++Sweep)
    {
        if (Deadline.Passed())
        {
            Why = FString::Printf(TEXT("budgetSeconds (%g s) ran out with the snow still settling after %d sweeps, so no snow was laid: raise budgetSeconds, or lower maxSites"),
                                  Sampling.BudgetSeconds, Sweep);
            return false;
        }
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
        Field.bSettled = Moved <= 1e-6 * FMath::Max(1.0, Field.FallenCm3);
    }
    return true;
}
} // namespace McpWeather
