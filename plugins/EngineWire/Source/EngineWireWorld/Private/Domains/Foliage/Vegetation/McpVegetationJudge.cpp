// Copyright (c) 2025 EngineWire Contributors
//
// The rules plants are judged by (McpVegetation.h), shared by the growth that keeps them and the audit that checks them.

#include "Domains/Foliage/Vegetation/McpVegetation.h"

namespace McpVegetation
{
void FPlantGrid::Build(const TArray<FPlant>& Plants, const TArray<int32>& Which, double InCell)
{
    Cell = FMath::Max(InCell, 1.0);
    Cells.Reset();
    for (const int32 Index : Which)
    {
        Cells.FindOrAdd(Key(Plants[Index].At)).Add(Index);
    }
}

double ScaleForAge(const FSpecies& Species, double Age)
{
    const double Grown = Species.MaxAge > 0.0 ? FMath::Clamp(Age / Species.MaxAge, 0.0, 1.0) : 1.0;
    return FMath::Lerp(Species.MinScale, Species.MaxScale, Grown);
}

double CollisionRadius(const FPlant& Plant, const TArray<FSpecies>& Species)
{
    return Species[Plant.Species].CollisionRadiusCm * Plant.Scale;
}

bool Collide(const FPlant& A, const FPlant& B, const TArray<FSpecies>& Species, double AllowedOverlap)
{
    if (Species[A.Species].Layer != Species[B.Species].Layer)
    {
        return false;
    }
    const double Reach = (CollisionRadius(A, Species) + CollisionRadius(B, Species)) * (1.0 - AllowedOverlap);
    return FVector2D::DistSquared(A.At, B.At) < Reach * Reach;
}

bool ShadedBy(const FPlant& Plant, const FPlant& Other, const TArray<FSpecies>& Species)
{
    const FSpecies& Mine = Species[Plant.Species];
    const FSpecies& Theirs = Species[Other.Species];
    const double Shade = Theirs.ShadeRadiusCm * Other.Scale;
    const bool bAbove = Theirs.Layer > Mine.Layer || (Theirs.Layer == Mine.Layer && Shade > Mine.ShadeRadiusCm * Plant.Scale);
    return !Mine.bGrowsInShade && bAbove && FVector2D::DistSquared(Plant.At, Other.At) < Shade * Shade;
}

FJudged Judge(const TArray<FPlant>& Plants, const TArray<FSpecies>& Species, const FJudgeRules& Rules)
{
    FJudged Out;
    TMap<int32, TArray<int32>> Layers;
    double MaxShade = 0.0;
    TArray<int32> All;
    for (int32 Index = 0; Index < Plants.Num(); ++Index)
    {
        Layers.FindOrAdd(Species[Plants[Index].Species].Layer).Add(Index);
        MaxShade = FMath::Max(MaxShade, Species[Plants[Index].Species].ShadeRadiusCm * Plants[Index].Scale);
        All.Add(Index);
    }
    FPlantGrid Grid;
    for (const TPair<int32, TArray<int32>>& Layer : Layers)
    {
        double MaxRadius = 0.0;
        for (const int32 Index : Layer.Value)
        {
            MaxRadius = FMath::Max(MaxRadius, CollisionRadius(Plants[Index], Species));
        }
        Grid.Build(Plants, Layer.Value, 2.0 * MaxRadius);
        for (const int32 A : Layer.Value)
        {
            Grid.Near(Plants[A].At, 2.0 * MaxRadius, [&](int32 B) {
                if (B > A && Collide(Plants[A], Plants[B], Species, Rules.AllowedOverlap))
                {
                    Out.Collisions.Emplace(A, B);
                }
            });
        }
    }
    Grid.Build(Plants, All, MaxShade);
    for (int32 A = 0; A < Plants.Num(); ++A)
    {
        int32 By = INDEX_NONE;
        if (!Species[Plants[A].Species].bGrowsInShade)
        {
            Grid.Near(Plants[A].At, MaxShade, [&](int32 B) { By = By == INDEX_NONE && B != A && ShadedBy(Plants[A], Plants[B], Species) ? B : By; });
        }
        if (By != INDEX_NONE)
        {
            Out.Shade.Emplace(A, By);
        }
    }
    Out.Count.Init(0, Species.Num());
    for (const FPlant& Plant : Plants)
    {
        Out.Count[Plant.Species] += !Rules.Area.bIsValid || Rules.Area.IsInside(Plant.At) ? 1 : 0;
    }
    const double Hectares = Rules.Area.bIsValid ? Rules.Area.GetArea() / 1.0e8 : 0.0;
    for (int32 Kind = 0; Kind < Species.Num(); ++Kind)
    {
        const double PerHectare = Hectares > 0.0 ? Out.Count[Kind] / Hectares : 0.0;
        const double Min = Rules.MinPerHectare.IsValidIndex(Kind) ? Rules.MinPerHectare[Kind] : -1.0;
        const double Max = Rules.MaxPerHectare.IsValidIndex(Kind) ? Rules.MaxPerHectare[Kind] : -1.0;
        Out.PerHectare.Add(PerHectare);
        Out.Density.Add(Hectares <= 0.0 || (Min < 0.0 && Max < 0.0) ? 0 : Min >= 0.0 && PerHectare < Min ? -1 : Max >= 0.0 && PerHectare > Max ? -2 : 1);
    }
    return Out;
}
} // namespace McpVegetation
