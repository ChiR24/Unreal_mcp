// Copyright (c) 2025 EngineWire Contributors
//
// The sky a surface sees (McpWeather.h): the precipitation's fall directions, the sky plane above everything that can
// stop a particle, and a point's exposure: Fearing's particles, one along each direction of the cone, counted where
// they reach the point unblocked, each traced the way it falls, from the sky plane down.

#include "Weather/McpWeather.h"

#include "CollisionQueryParams.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/Actor.h"

namespace McpWeather
{
namespace
{
FVector VectorField(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Name, const FVector& Default)
{
    const TSharedPtr<FJsonObject>* Given = nullptr;
    if (!Payload->TryGetObjectField(Name, Given))
    {
        return Default;
    }
    return FVector(GetJsonNumberField(*Given, TEXT("x"), Default.X), GetJsonNumberField(*Given, TEXT("y"), Default.Y), GetJsonNumberField(*Given, TEXT("z"), Default.Z));
}

} // namespace

// What falls: snow by default; the fall direction is the fall speed down plus the wind (both m/s).
FPrecip PrecipOf(const TSharedPtr<FJsonObject>& Payload)
{
    FPrecip P;
    P.bSnow = !GetJsonStringField(Payload, TEXT("precipitation"), TEXT("snow")).Equals(TEXT("rain"), ESearchCase::IgnoreCase);
    const double Fall = FMath::Max(0.1, GetJsonNumberField(Payload, TEXT("fallSpeedMs"), P.bSnow ? 1.0 : 6.5));
    const FVector Wind = VectorField(Payload, TEXT("windMs"), FVector::ZeroVector) * FVector(1.0, 1.0, 0.0);
    P.Fall = (Wind + FVector(0.0, 0.0, -Fall)).GetSafeNormal();
    P.ConeDeg = FMath::Clamp(GetJsonNumberField(Payload, TEXT("coneDeg"), P.bSnow ? 15.0 : 3.0), 0.0, 60.0);
    P.RateMmH = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("rateMmH"), P.bSnow ? 2.0 : 5.0));
    P.Hours = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("hours"), 2.0));
    P.SnowDensity = FMath::Clamp(GetJsonNumberField(Payload, TEXT("snowDensity"), 100.0), 20.0, 900.0);
    P.ReposeDeg = FMath::Clamp(GetJsonNumberField(Payload, TEXT("reposeDeg"), 50.0), 1.0, 89.0);
    P.FilmMm = FMath::Max(0.01, GetJsonNumberField(Payload, TEXT("filmMm"), 0.5));
    P.DryingMmH = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("dryingMmH"), 0.2));
    return P;
}

// How finely: the probes' Blueprint traces the visibility channel (TraceTypeQuery1), so the compile does too.
FSampling SamplingOf(const TSharedPtr<FJsonObject>& Payload)
{
    FSampling S;
    S.SiteCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("siteCm"), 50.0), 2.0, 1000.0);
    S.MinSiteCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("minSiteCm"), 6.0), 1.0, S.SiteCm);
    S.Rays = FMath::Clamp(GetJsonIntField(Payload, TEXT("rays"), 192), 16, 4096);
    S.Refine = FMath::Clamp(GetJsonNumberField(Payload, TEXT("refine"), 0.2), 0.01, 1.0);
    S.MaxSites = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxSites"), 40000), 100, 400000);
    S.BudgetSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("budgetSeconds"), 300.0), 1.0, 3600.0);
    S.Channel = ECC_Visibility;
    return S;
}

TArray<FVector> SkyDirections(const FPrecip& Precip, int32 Count)
{
    // a Fibonacci spiral over the spherical cap: cos(theta) uniform in [cos(cone), 1] is uniform in solid angle, and
    // the golden-angle turns spread the directions evenly round it
    const FVector Axis = -Precip.Fall.GetSafeNormal();
    FVector Tx, Ty;
    Axis.FindBestAxisVectors(Tx, Ty);
    const double CosCone = FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(Precip.ConeDeg, 0.0, 89.0)));
    const double Golden = PI * (3.0 - FMath::Sqrt(5.0));
    TArray<FVector> Out;
    Out.Reserve(Count);
    for (int32 I = 0; I < Count; ++I)
    {
        const double CosT = 1.0 - (1.0 - CosCone) * (I + 0.5) / Count;
        const double SinT = FMath::Sqrt(FMath::Max(0.0, 1.0 - CosT * CosT));
        const double Phi = Golden * I;
        Out.Add((Axis * CosT + Tx * (SinT * FMath::Cos(Phi)) + Ty * (SinT * FMath::Sin(Phi))).GetSafeNormal());
    }
    return Out;
}

double SkyTop(const UWorld& World, int32 Channel, double Top, const TArray<const AActor*>& Ignore, const AActor*& OutBy)
{
    // Every loaded level's geometry that stops a trace on the channel, whoever's level it lies in and whether or not it
    // is laid (a bridge over the street laid, foliage, a landscape, a roof): the particles meet all of it, so the plane
    // they start on lies above all of it. The actors the call leaves out of the sky test are not counted: the plane may
    // lie below them. A component that is not registered is in no scene and stops nothing.
    const ECollisionChannel Traced = static_cast<ECollisionChannel>(Channel);
    double Highest = -TNumericLimits<double>::Max();
    const AActor* HighestBy = nullptr;
    for (const ULevel* Level : World.GetLevels())
    {
        if (!Level)
        {
            continue;
        }
        for (const AActor* Actor : Level->Actors)
        {
            if (!IsValid(Actor) || Ignore.Contains(Actor))
            {
                continue;
            }
            TInlineComponentArray<UPrimitiveComponent*> Parts;
            Actor->GetComponents(Parts);
            for (const UPrimitiveComponent* Part : Parts)
            {
                if (Part && Part->IsRegistered() && Part->IsQueryCollisionEnabled() && Part->GetCollisionResponseToChannel(Traced) == ECR_Block)
                {
                    const double Z = Part->Bounds.Origin.Z + Part->Bounds.BoxExtent.Z;
                    if (FMath::IsFinite(Z) && Z > Highest)
                    {
                        Highest = Z, HighestBy = Actor;
                    }
                }
            }
        }
    }
    OutBy = Highest >= Top ? HighestBy : nullptr;
    return FMath::Max(Top, Highest) + SkyMarginCm;
}

void ExposureAt(const UWorld& World, const FVector& Pos, const FVector& Normal, const TArray<FVector>& Dirs, double SkyZ, int32 Channel,
                const TArray<const AActor*>& Ignore, double& OutExposure, double& OutCatch)
{
    FCollisionQueryParams Params(SCENE_QUERY_STAT(McpWeatherSky), true);
    for (const AActor* Each : Ignore)
    {
        Params.AddIgnoredActor(Each);
    }
    // aimed a little off the surface, so its own triangles do not stop what reaches it
    const FVector From = Pos + Normal * SiteLiftCm;
    int32 Reached = 0;
    double Caught = 0.0, Gauge = 0.0;
    for (const FVector& Dir : Dirs)
    {
        Gauge += FMath::Max(0.0, Dir.Z);
        const double Facing = FVector::DotProduct(Normal, Dir);
        if (Facing <= 0.0 || Dir.Z <= 1e-3)
        {
            continue; // from behind the surface, or never coming from the sky plane
        }
        // from the sky plane down to the site, as the flake falls: a one-sided mesh stops it only on its face, as the
        // running game's traces do (an inward-facing sky dome, met from above on its back, lets it through)
        if (!World.LineTraceTestByChannel(SkyStart(From, Dir, SkyZ), From, static_cast<ECollisionChannel>(Channel), Params))
        {
            ++Reached;
            Caught += Facing;
        }
    }
    OutExposure = Dirs.Num() > 0 ? double(Reached) / Dirs.Num() : 0.0;
    // the water a surface piece catches against what an open level gauge does: each unblocked direction brings its
    // flux through the piece's projected area (n . w), the gauge's through its own (z . w)
    OutCatch = Gauge > 0.0 ? Caught / Gauge : 0.0;
}
} // namespace McpWeather
