// Copyright (c) 2025 EngineWire Contributors
//
// What the reply says covers the laid surfaces (McpWeather.h): the sky plane and the actor whose geometry sets it, the
// sky domes passed through, and over each fully covered upward site the first thing a flake falling onto it meets,
// along the first direction of the cone that faces the site: on its way down, or else on the way back up (a ceiling
// facing down, met only from below), its area summed by actor. A mesh that encloses the level from above and blocks
// what falls onto it from above (a sky box, a sky dome with two-sided or simple collision), or a dome that does not
// hold every other blocking actor's footprint, covers every site inside it, and is named here so the call can leave
// it out (skyIgnore). Geometry in a level the caller may not see shelters all the same (the running game meets it),
// but the reply never names or places it: it is counted in one row, and the sky plane's height, which is its top, is
// given only when geometry the caller may see sets it; a dome in such a level is passed through, but not named.

#include "Weather/McpWeather.h"

#include "Async/ParallelFor.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"

namespace McpWeather
{
namespace
{
/** The most actors the shelter rows name, those covering the most first. */
constexpr int32 ShelterRowsNamed = 8;

/** The first thing a flake falling onto Site meets, along the first of Dirs that faces it: on its way down from the sky
 *  plane, or else on the way back up from the site; null when none faces it. */
const AActor* ShelterOver(const UWorld& World, const FField& Field, const FSite& Site, const TArray<FVector>& Dirs, int32 Channel)
{
    FCollisionQueryParams Params(SCENE_QUERY_STAT(McpWeatherShelter), true);
    for (const AActor* Each : Field.SkyIgnore)
    {
        Params.AddIgnoredActor(Each);
    }
    const ECollisionChannel Traced = static_cast<ECollisionChannel>(Channel);
    const FVector From = Site.Pos + Site.Normal * SiteLiftCm;
    for (const FVector& Dir : Dirs)
    {
        if (FVector::DotProduct(Site.Normal, Dir) > 0.0 && Dir.Z > 1e-3)
        {
            const FVector Sky = SkyStart(From, Dir, Field.SkyZ);
            FHitResult Hit;
            const bool bMet = World.LineTraceSingleByChannel(Hit, Sky, From, Traced, Params) || World.LineTraceSingleByChannel(Hit, From, Sky, Traced, Params);
            return bMet ? Hit.GetActor() : nullptr;
        }
    }
    return nullptr;
}

TSharedPtr<FJsonObject> ShelterRow(double Area, double UpArea)
{
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetNumberField(TEXT("coveredM2"), McpFindings::Round(Area * 1e-4, 1e-3));
    Row->SetNumberField(TEXT("coveredPct"), McpFindings::Round(UpArea > 0.0 ? 100.0 * Area / UpArea : 0.0, 1e-2));
    return Row;
}
} // namespace

void ReportShelter(const UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const FField& Field, FJsonObject& Out)
{
    // the sky plane lies 100 cm over the top of what sets it: given, with what that is, only when the caller may see it
    if (McpCapabilityPrincipal::ActiveRequestPermitsObject(Field.SkyBy))
    {
        Out.SetNumberField(TEXT("skyZ"), McpFindings::Round(Field.SkyZ, 0.01));
        if (Field.SkyBy)
        {
            Out.SetStringField(TEXT("skySetBy"), Field.SkyBy->GetActorLabel());
        }
    }
    // the sky domes passed through, those the caller may see by name
    TArray<TSharedPtr<FJsonValue>> Domes;
    for (const AActor* Dome : Field.SkyDomes)
    {
        if (McpCapabilityPrincipal::ActiveRequestPermitsObject(Dome))
        {
            Domes.Add(MakeShared<FJsonValueString>(Dome->GetActorLabel()));
        }
    }
    if (Domes.Num() > 0)
    {
        Out.SetArrayField(TEXT("skyDomes"), Domes);
    }
    // the upward sites no flake reaches (coveredUpwardPct's), each traced once while the game thread waits
    TArray<int32> Covered;
    double UpArea = 0.0;
    for (int32 I = 0; I < Field.Sites.Num(); ++I)
    {
        const FSite& S = Field.Sites[I];
        UpArea += S.Normal.Z > 0.7 ? S.Area : 0.0;
        if (S.Normal.Z > 0.7 && S.Exposure == 0.0)
        {
            Covered.Add(I);
        }
    }
    const TArray<FVector> Dirs = SkyDirections(Precip, Sampling.Rays);
    TArray<const AActor*> Over;
    Over.SetNumZeroed(Covered.Num());
    ParallelFor(Covered.Num(), [&](int32 K) { Over[K] = ShelterOver(World, Field, Field.Sites[Covered[K]], Dirs, Sampling.Channel); });
    TMap<const AActor*, double> AreaBy;
    for (int32 K = 0; K < Covered.Num(); ++K)
    {
        if (Over[K])
        {
            AreaBy.FindOrAdd(Over[K]) += Field.Sites[Covered[K]].Area;
        }
    }
    // the actors the caller may see by name, the largest first; the geometry of levels it may not see in one row, counted
    TArray<TPair<const AActor*, double>> Seen;
    int32 Unseen = 0;
    double UnseenArea = 0.0;
    for (const TPair<const AActor*, double>& Each : AreaBy)
    {
        if (McpCapabilityPrincipal::ActiveRequestPermitsObject(Each.Key))
        {
            Seen.Add(Each);
        }
        else
        {
            ++Unseen, UnseenArea += Each.Value;
        }
    }
    Seen.Sort([](const TPair<const AActor*, double>& A, const TPair<const AActor*, double>& B) { return A.Value > B.Value; });
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 K = 0; K < Seen.Num() && K < ShelterRowsNamed; ++K)
    {
        const TSharedPtr<FJsonObject> Row = ShelterRow(Seen[K].Value, UpArea);
        Row->SetStringField(TEXT("actor"), Seen[K].Key->GetActorLabel());
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    if (Unseen > 0)
    {
        const TSharedPtr<FJsonObject> Row = ShelterRow(UnseenArea, UpArea);
        Row->SetNumberField(TEXT("outsidePaths"), Unseen);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Out.SetArrayField(TEXT("shelter"), Rows);
}
} // namespace McpWeather
