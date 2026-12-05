// Copyright (c) 2025 EngineWire Contributors
//
// What vegetation reads from the level (McpVegetation.h): the foliage types' own ecology, the instances standing in an
// area (the level's foliage as the budget audit counts it is core's McpFoliageMeasure.h).

#include "Domains/Foliage/Vegetation/McpVegetation.h"

#include "Domains/Foliage/McpFoliagePrivate.h"

namespace McpVegetation
{
FSpecies SpeciesOf(const UFoliageType* Type)
{
    FSpecies Out;
    Out.CollisionRadiusCm = FMath::Max(1.0, static_cast<double>(Type->CollisionRadius));
    Out.ShadeRadiusCm = FMath::Max(0.0, static_cast<double>(Type->ShadeRadius));
    Out.bGrowsInShade = Type->bCanGrowInShade;
    Out.Priority = Type->OverlapPriority;
    Out.MinScale = FMath::Max(0.01, static_cast<double>(Type->ProceduralScale.Min));
    Out.MaxScale = FMath::Max(Out.MinScale, static_cast<double>(Type->ProceduralScale.Max));
    Out.MaxAge = FMath::Max(0.0, static_cast<double>(Type->MaxAge));
    Out.InitialAgeMax = FMath::Max(0.0, static_cast<double>(Type->MaxInitialAge));
    Out.SeedsPerYear = FMath::Max(0, Type->SeedsPerStep);
    Out.SpreadCm = FMath::Max(0.0, static_cast<double>(Type->AverageSpreadDistance));
    Out.SpreadVarianceCm = FMath::Max(0.0, static_cast<double>(Type->SpreadVariance));
    // InitialSeedDensity is seeds along 10 m, squared over 10 m x 10 m: a hundred such squares make a hectare.
    Out.InitialPerHectare = 100.0 * Type->InitialSeedDensity * Type->InitialSeedDensity;
    Out.MinSlopeDeg = Type->GroundSlopeAngle.Min;
    Out.MaxSlopeDeg = Type->GroundSlopeAngle.Max;
    Out.MinHeightCm = Type->Height.Min;
    Out.MaxHeightCm = Type->Height.Max;
    return Out;
}

TArray<FStanding> ReadStanding(UWorld* World, const TArray<UFoliageType*>& Types, const FBox2D& Area)
{
    TArray<FStanding> Out;
    for (AInstancedFoliageActor* IFA : McpFoliageHandlers::AllFoliageActors(World))
    {
        for (int32 Kind = 0; Kind < Types.Num(); ++Kind)
        {
            const FFoliageInfo* Info = IFA->FindInfo(Types[Kind]);
            for (int32 Index = 0; Info && Index < Info->Instances.Num(); ++Index)
            {
                const FFoliageInstance& Instance = Info->Instances[Index];
                const FVector Location(Instance.Location);
                if (!Area.bIsValid || Area.IsInside(FVector2D(Location)))
                {
                    const double Scale = FMath::Max(Instance.DrawScale3D.X, Instance.DrawScale3D.Y);
                    Out.Add({Location, Scale, Kind, IFA, Index});
                }
            }
        }
    }
    return Out;
}
} // namespace McpVegetation
