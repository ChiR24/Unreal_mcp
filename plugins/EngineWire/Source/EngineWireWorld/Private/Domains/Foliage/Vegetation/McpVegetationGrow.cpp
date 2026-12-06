// Copyright (c) 2025 EngineWire Contributors
//
// The competition compile_vegetation grows (McpVegetation.h): seeded, then year by year aged, spread and thinned, so
// that what is left has no two plants of a layer colliding and no plant in shade it cannot grow in.

#include "Domains/Foliage/Vegetation/McpVegetation.h"

#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"

namespace McpVegetation
{
namespace
{
struct FGrower
{
    const FGrowSpec& Spec;
    const FGround& Ground;
    FGrowth& Out;
    TArray<FPlant>& Plants;
    TArray<uint8> Dead;

    // A plant may take root where the ground is, within its species' slope and height, and with room for it full grown.
    bool Fits(int32 Kind, const FVector2D& At) const
    {
        const FSpecies& Species = Spec.Species[Kind];
        double Z = 0.0, Slope = 0.0, Clearance = 0.0;
        return Spec.Area.IsInside(At) && Ground.Sample(At, Z, Slope, Clearance) && Slope >= Species.MinSlopeDeg && Slope <= Species.MaxSlopeDeg &&
               Z >= Species.MinHeightCm && Z <= Species.MaxHeightCm && Clearance >= Species.CollisionRadiusCm * Species.MaxScale &&
               (!Spec.Zones || InItsZone(*Spec.Zones, Spec.SpeciesZones.IsValidIndex(Kind) ? Spec.SpeciesZones[Kind] : 0, At));
    }

    bool Seed(int32 Kind, const FVector2D& At, double Age)
    {
        if (Plants.Num() >= Spec.MaxPlants)
        {
            Out.bCapped = true;
            return false;
        }
        if (!Fits(Kind, At))
        {
            ++Out.Unfit;
            return true;
        }
        Plants.Add({At, Kind, Age, ScaleForAge(Spec.Species[Kind], Age), false});
        Dead.Add(0);
        ++Out.Seeded;
        return true;
    }

    // Who dies when two collide: never a plant that stood before; else the lower priority, the smaller, the younger.
    int32 Loser(int32 A, int32 B) const
    {
        const FPlant& PA = Plants[A];
        const FPlant& PB = Plants[B];
        if (PA.bStanding != PB.bStanding)
        {
            return PA.bStanding ? B : A;
        }
        const double PriA = Spec.Species[PA.Species].Priority, PriB = Spec.Species[PB.Species].Priority;
        if (PriA != PriB)
        {
            return PriA < PriB ? A : B;
        }
        if (PA.Scale != PB.Scale)
        {
            return PA.Scale < PB.Scale ? A : B;
        }
        return PA.Age < PB.Age ? A : PB.Age < PA.Age ? B : FMath::Max(A, B);
    }

    void Thin()
    {
        TMap<int32, TArray<int32>> Layers;
        TArray<int32> Living;
        double MaxShade = 0.0;
        for (int32 Index = 0; Index < Plants.Num(); ++Index)
        {
            Layers.FindOrAdd(Spec.Species[Plants[Index].Species].Layer).Add(Index);
            Living.Add(Index);
            MaxShade = FMath::Max(MaxShade, Spec.Species[Plants[Index].Species].ShadeRadiusCm * Plants[Index].Scale);
        }
        FPlantGrid Grid;
        for (const TPair<int32, TArray<int32>>& Layer : Layers)
        {
            double MaxRadius = 0.0;
            for (const int32 Index : Layer.Value)
            {
                MaxRadius = FMath::Max(MaxRadius, CollisionRadius(Plants[Index], Spec.Species));
            }
            Grid.Build(Plants, Layer.Value, 2.0 * MaxRadius);
            for (const int32 A : Layer.Value)
            {
                Grid.Near(Plants[A].At, 2.0 * MaxRadius, [&](int32 B) {
                    if (B != A && !Dead[A] && !Dead[B] && !(Plants[A].bStanding && Plants[B].bStanding) && Collide(Plants[A], Plants[B], Spec.Species, Spec.AllowedOverlap))
                    {
                        Dead[Loser(A, B)] = 1;
                        ++Out.Crowded;
                    }
                });
            }
        }
        // Shade after crowding: only the living cast it, and a plant dying of shade frees room without making a collision.
        Grid.Build(Plants, Living, MaxShade);
        for (int32 A = 0; A < Plants.Num(); ++A)
        {
            if (Dead[A] || Plants[A].bStanding || Spec.Species[Plants[A].Species].bGrowsInShade)
            {
                continue;
            }
            bool bShaded = false;
            Grid.Near(Plants[A].At, MaxShade, [&](int32 B) { bShaded = bShaded || (B != A && !Dead[B] && ShadedBy(Plants[A], Plants[B], Spec.Species)); });
            Dead[A] = bShaded ? 1 : 0;
            Out.Shaded += bShaded ? 1 : 0;
        }
        Compact();
    }

    void Compact()
    {
        int32 Kept = 0;
        for (int32 Index = 0; Index < Plants.Num(); ++Index)
        {
            if (!Dead[Index])
            {
                Plants[Kept++] = Plants[Index];
            }
        }
        Plants.SetNum(Kept);
        Dead.Init(0, Kept);
    }
};
} // namespace

FGrowth Grow(const FGrowSpec& Spec, const FGround& Ground, const TArray<FPlant>& Standing)
{
    FGrowth Out;
    Out.Plants = Standing;
    for (FPlant& Plant : Out.Plants)
    {
        Plant.bStanding = true;
    }
    FGrower Grower{Spec, Ground, Out, Out.Plants, {}};
    Grower.Dead.Init(0, Out.Plants.Num());
    FRandomStream Random(Spec.Seed);
    const double Hectares = Spec.Area.bIsValid ? Spec.Area.GetArea() / 1.0e8 : 0.0;
    for (int32 Kind = 0; Kind < Spec.Species.Num(); ++Kind)
    {
        // In doubles and capped by MaxPlants (Seed stops there too): a per-hectare density over a wide area passed int32.
        const int64 Count = static_cast<int64>(FMath::Min(FMath::RoundToDouble(Spec.Species[Kind].InitialPerHectare * Hectares), double(Spec.MaxPlants)));
        for (int64 Index = 0; Index < Count; ++Index)
        {
            if ((Index & 1023) == 0 && Spec.Deadline > 0.0 && FPlatformTime::Seconds() > Spec.Deadline)
            {
                Out.bTimedOut = true;
                break;
            }
            const FVector2D At(Random.FRandRange(Spec.Area.Min.X, Spec.Area.Max.X), Random.FRandRange(Spec.Area.Min.Y, Spec.Area.Max.Y));
            if (!Grower.Seed(Kind, At, Random.FRandRange(0.0, Spec.Species[Kind].InitialAgeMax)))
            {
                break;
            }
        }
    }
    Grower.Thin();
    for (int32 Year = 0; Year < Spec.Years; ++Year)
    {
        if (Spec.Deadline > 0.0 && FPlatformTime::Seconds() > Spec.Deadline)
        {
            Out.bTimedOut = true;
            break;
        }
        for (int32 Index = 0; Index < Out.Plants.Num(); ++Index)
        {
            FPlant& Plant = Out.Plants[Index];
            const FSpecies& Species = Spec.Species[Plant.Species];
            if (!Plant.bStanding)
            {
                Plant.Age += 1.0;
                Plant.Scale = ScaleForAge(Species, Plant.Age);
                Grower.Dead[Index] = Species.LifespanYears > 0.0 && Plant.Age > Species.LifespanYears ? 1 : 0;
                Out.Aged += Grower.Dead[Index];
            }
        }
        Grower.Compact();
        // Seeds from the plants grown here past half their age, each at its species' spread: none from those that stood.
        const int32 Parents = Out.Plants.Num();
        for (int32 Index = 0; Index < Parents && !Out.bCapped; ++Index)
        {
            const FPlant Parent = Out.Plants[Index];
            const FSpecies& Species = Spec.Species[Parent.Species];
            for (int32 Seed = 0; !Parent.bStanding && Parent.Age >= 0.5 * Species.MaxAge && Seed < Species.SeedsPerYear; ++Seed)
            {
                const double Distance = FMath::Max(0.0, Species.SpreadCm + Random.FRandRange(-Species.SpreadVarianceCm, Species.SpreadVarianceCm));
                const double Angle = Random.FRandRange(0.0, 2.0 * DOUBLE_PI);
                if (!Grower.Seed(Parent.Species, Parent.At + Distance * FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)), 0.0))
                {
                    break;
                }
            }
        }
        Grower.Thin();
        Out.Years = Year + 1;
    }
    return Out;
}
} // namespace McpVegetation
