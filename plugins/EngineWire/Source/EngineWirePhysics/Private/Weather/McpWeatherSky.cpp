// Copyright (c) 2025 EngineWire Contributors
//
// The sky a surface sees (McpWeather.h): the precipitation's fall directions, the sky domes passed through, the sky
// plane above everything else that can stop a particle, and a point's exposure: Fearing's particles, one along each
// direction of the cone, counted where they reach the point unblocked, each traced down from the sky plane and back up.

#include "Weather/McpWeather.h"

#include "Algo/AllOf.h"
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

// A component the traces meet: in a scene, querying, blocking the channel, and with collision of its own (the editor's
// builder brush blocks every channel but has no body, so nothing meets it).
bool Stops(UPrimitiveComponent& Part, ECollisionChannel Traced)
{
    return Part.IsRegistered() && Part.IsQueryCollisionEnabled() && Part.GetCollisionResponseToChannel(Traced) == ECR_Block
        && (Part.GetBodySetup() || Part.BodyInstance.IsValidBodyInstance());
}

/** An actor the traces meet, and the bounds of its parts that they meet. */
struct FBlocker
{
    const AActor* Actor = nullptr;
    FBox Box = FBox(ForceInit);
};

// Every loaded level's actors the traces meet, whoever's level they lie in, but Ignore's.
TArray<FBlocker> Blockers(const UWorld& World, ECollisionChannel Traced, const TArray<const AActor*>& Ignore)
{
    TArray<FBlocker> Out;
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
            FBlocker Each;
            Each.Actor = Actor;
            TInlineComponentArray<UPrimitiveComponent*> Parts;
            Actor->GetComponents(Parts);
            for (UPrimitiveComponent* Part : Parts)
            {
                if (!Part || !Stops(*Part, Traced))
                {
                    continue;
                }
                // ContainsNaN is true of a vector with any coordinate not finite
                const FBox Box = Part->Bounds.GetBox();
                if (!Box.Min.ContainsNaN() && !Box.Max.ContainsNaN())
                {
                    Each.Box += Box;
                }
            }
            if (Each.Box.IsValid)
            {
                Out.Add(Each);
            }
        }
    }
    return Out;
}

// Whether Own's footprint holds Of's.
bool Holds(const FBox& Own, const FBox& Of)
{
    return Own.Min.X <= Of.Min.X && Own.Min.Y <= Of.Min.Y && Own.Max.X >= Of.Max.X && Own.Max.Y >= Of.Max.Y;
}

// Whether Rest[K], whose footprint holds all the others', is a sky dome round them: it rises above them; over their
// middle a trace up meets its collision higher above them than the sky plane may lie (SkyMarginCm, so there the plane is
// inside it and a flake traced back up never meets it) while the same trace down does not; and level traces from
// halfway up that gap meet it on every side, out past its footprint. That is the inside of a one-sided shell round
// them, a sky sphere or a sky box. A solid lid or a sky box with simple collision is met from above too, and a plane
// facing down over them (a ceiling, a lone room's with nothing else in the level) is met by no level trace from under
// it, so each stays shelter. A round dome comes down to the plane near its rim, or cuts the corners of a square floor:
// it is the sky there too, so its middle alone is judged, and a probe goes where its flights stay clear (FlightsClear).
bool IsDome(const TArray<FBlocker>& Rest, int32 K, ECollisionChannel Traced)
{
    FBox Others(ForceInit);
    for (int32 I = 0; I < Rest.Num(); ++I)
    {
        if (I != K)
        {
            Others += Rest[I].Box;
        }
    }
    const FBox& Own = Rest[K].Box;
    if (!Others.IsValid || Own.Max.Z <= Others.Max.Z)
    {
        return false;
    }
    const AActor& Shell = *Rest[K].Actor;
    const FVector Low(Others.GetCenter().X, Others.GetCenter().Y, Others.Max.Z), High(Low.X, Low.Y, Own.Max.Z + SkyMarginCm);
    double Up = 0.0;
    if (!Meets(Shell, Traced, Low, High, &Up) || Meets(Shell, Traced, High, Low))
    {
        return false;
    }
    const double TopZ = FMath::Lerp(Low.Z, High.Z, Up);
    if (TopZ <= Low.Z + SkyMarginCm)
    {
        return false; // resting on them or close over them, as a ceiling on its walls
    }
    const FVector Mid(Low.X, Low.Y, 0.5 * (Low.Z + TopZ));
    const FVector Sides[4] = {FVector(Own.Max.X + SkyMarginCm, Mid.Y, Mid.Z), FVector(Own.Min.X - SkyMarginCm, Mid.Y, Mid.Z),
                              FVector(Mid.X, Own.Max.Y + SkyMarginCm, Mid.Z), FVector(Mid.X, Own.Min.Y - SkyMarginCm, Mid.Z)};
    return Algo::AllOf(Sides, [&](const FVector& Side) { return Meets(Shell, Traced, Mid, Side); });
}
} // namespace

bool Meets(const AActor& Actor, int32 Channel, const FVector& Start, const FVector& End, double* OutTime)
{
    const FCollisionQueryParams Params(SCENE_QUERY_STAT(McpWeatherDome), true);
    TInlineComponentArray<UPrimitiveComponent*> Parts;
    Actor.GetComponents(Parts);
    bool bMet = false;
    double First = 1.0;
    for (UPrimitiveComponent* Part : Parts)
    {
        FHitResult Hit;
        if (Part && Stops(*Part, static_cast<ECollisionChannel>(Channel)) && Part->LineTraceComponent(Hit, Start, End, Params))
        {
            bMet = true;
            First = FMath::Min(First, static_cast<double>(Hit.Time));
        }
    }
    if (OutTime)
    {
        *OutTime = First;
    }
    return bMet;
}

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

TArray<const AActor*> SkyDomes(const UWorld& World, int32 Channel, const TArray<const AActor*>& Ignore)
{
    // peeled outermost first: once a dome is passed through, the next shell inside it may hold all the rest
    const ECollisionChannel Traced = static_cast<ECollisionChannel>(Channel);
    TArray<FBlocker> Rest = Blockers(World, Traced, Ignore);
    TArray<const AActor*> Domes;
    for (bool bPeeled = true; bPeeled;)
    {
        bPeeled = false;
        FBox All(ForceInit);
        for (const FBlocker& Each : Rest)
        {
            All += Each.Box;
        }
        for (int32 K = 0; K < Rest.Num() && !bPeeled; ++K)
        {
            // a dome's footprint holds all the others': it is the whole of theirs and its own
            if (Holds(Rest[K].Box, All) && IsDome(Rest, K, Traced))
            {
                Domes.Add(Rest[K].Actor);
                Rest.RemoveAt(K);
                bPeeled = true;
            }
        }
    }
    return Domes;
}

double SkyTop(const UWorld& World, int32 Channel, double Top, const TArray<const AActor*>& Ignore, const AActor*& OutBy)
{
    // Every loaded level's geometry that stops a trace on the channel, whoever's level it lies in and whether or not it
    // is laid (a bridge over the street laid, foliage, a landscape, a roof): the particles meet all of it, so the plane
    // they start on lies above all of it. The actors the sky test passes through (skyIgnore's and the sky domes) are
    // not counted: the plane may lie below them, inside a dome, so a flake traced back up never meets it.
    double Highest = -TNumericLimits<double>::Max();
    const AActor* HighestBy = nullptr;
    for (const FBlocker& Each : Blockers(World, static_cast<ECollisionChannel>(Channel), Ignore))
    {
        if (Each.Box.Max.Z > Highest)
        {
            Highest = Each.Box.Max.Z, HighestBy = Each.Actor;
        }
    }
    OutBy = Highest >= Top ? HighestBy : nullptr;
    return FMath::Max(Top, Highest) + SkyMarginCm;
}

int32 ExposureAt(const UWorld& World, const FVector& Pos, const FVector& Normal, const TArray<FVector>& Dirs, double SkyZ, int32 Channel,
                 const TArray<const AActor*>& Ignore, double& OutExposure, double& OutCatch)
{
    FCollisionQueryParams Params(SCENE_QUERY_STAT(McpWeatherSky), true);
    for (const AActor* Each : Ignore)
    {
        Params.AddIgnoredActor(Each);
    }
    const ECollisionChannel Traced = static_cast<ECollisionChannel>(Channel);
    // aimed a little off the surface, so its own triangles do not stop what reaches it
    const FVector From = Pos + Normal * SiteLiftCm;
    int32 Reached = 0, Traces = 0;
    double Caught = 0.0, Gauge = 0.0;
    for (const FVector& Dir : Dirs)
    {
        Gauge += FMath::Max(0.0, Dir.Z);
        const double Facing = FVector::DotProduct(Normal, Dir);
        if (Facing <= 0.0 || Dir.Z <= 1e-3)
        {
            continue; // from behind the surface, or never coming from the sky plane
        }
        // the flake's path both ways, as the running game's traces meet a one-sided mesh only on its face: down from
        // the sky plane as it falls (a roof facing up stops it), then back up from the site (a ceiling facing down,
        // passed on its back on the way down, stops it too)
        const FVector Sky = SkyStart(From, Dir, SkyZ);
        Traces += 1;
        if (World.LineTraceTestByChannel(Sky, From, Traced, Params))
        {
            continue;
        }
        Traces += 1;
        if (!World.LineTraceTestByChannel(From, Sky, Traced, Params))
        {
            ++Reached;
            Caught += Facing;
        }
    }
    OutExposure = Dirs.Num() > 0 ? double(Reached) / Dirs.Num() : 0.0;
    // the water a surface piece catches against what an open level gauge does: each unblocked direction brings its
    // flux through the piece's projected area (n . w), the gauge's through its own (z . w)
    OutCatch = Gauge > 0.0 ? Caught / Gauge : 0.0;
    return Traces;
}
} // namespace McpWeather
