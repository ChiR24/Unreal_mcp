// Copyright (c) 2025 EngineWire Contributors

#include "Biome/McpBiome.h"

#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"

namespace McpBiome
{
namespace
{
// Instances bucketed on a square grid as wide as the widest reach any pair can need, so a dart is checked against the
// 3 x 3 buckets round it only.
struct FHash
{
    double Bucket = 100.0;
    TMap<FIntPoint, TArray<int32>> Cells;

    FIntPoint Key(const FVector2D& At) const { return FIntPoint(FMath::FloorToInt(At.X / Bucket), FMath::FloorToInt(At.Y / Bucket)); }
    void Add(const FVector2D& At, int32 Index) { Cells.FindOrAdd(Key(At)).Add(Index); }
};

struct FSolver
{
    const FRequest& Request;
    FResult Result;
    FHash Hash;

    explicit FSolver(const FRequest& InRequest) : Request(InRequest)
    {
        double Reach = 1.0;
        for (const FSpecies& Each : Request.Species)
        {
            Reach = FMath::Max3(Reach, Each.SpacingCm, 2.0 * Each.RadiusCm * Each.Scale.Y);
        }
        Hash.Bucket = Reach;
    }

    // Slope is the range of faces the spot may stand on: every one of them inside the species' rule.
    bool GroundFits(const FSpecies& Species, double Z, const FVector2D& Slope) const
    {
        return Slope.X >= Species.SlopeDeg.X && Slope.Y <= Species.SlopeDeg.Y && Z >= Species.HeightCm.X && Z <= Species.HeightCm.Y;
    }

    bool ClearOfRoads(const FVector2D& At, double Radius) const
    {
        for (const FRoad& Road : Request.Roads)
        {
            if (DistanceToPolyline2D(At, Road.Points) < Road.ClearanceCm + Radius)
            {
                return false;
            }
        }
        return true;
    }

    // Judged on what the mesh draws: its bounds' farthest reach in plan, wider by how far a tilt to the ground leans its top.
    bool ClearOfSightlines(const FVector& Location, const FVector& Normal, const FSpecies& Species, double Scale) const
    {
        const double Lean = Species.bAlignToNormal ? FMath::Max(FMath::Abs(Species.TopCm), FMath::Abs(Species.BottomCm)) * FVector2D(Normal).Size() : 0.0;
        for (const FSightline& Line : Request.Sightlines)
        {
            if (BlocksSightline(Line, Location, (Species.SightRadiusCm + Lean) * Scale, Species.BottomCm * Scale, Species.TopCm * Scale))
            {
                return false;
            }
        }
        return true;
    }

    // Same species: Spacing apart; any other: footprints apart (both radii, each at its own scale).
    bool ClearOfOthers(int32 SpeciesIndex, const FVector2D& At, double Radius) const
    {
        const FSpecies& Species = Request.Species[SpeciesIndex];
        const FIntPoint Center = Hash.Key(At);
        for (int32 DY = -1; DY <= 1; ++DY)
        {
            for (int32 DX = -1; DX <= 1; ++DX)
            {
                const TArray<int32>* Bucket = Hash.Cells.Find(Center + FIntPoint(DX, DY));
                if (!Bucket)
                {
                    continue;
                }
                for (int32 Index : *Bucket)
                {
                    const FInstance& Other = Result.Instances[Index];
                    const double Distance = FVector2D::Distance(At, FVector2D(Other.Location));
                    const double Need = Other.Species == SpeciesIndex ? FMath::Max(Species.SpacingCm, 2.0 * Radius)
                                                                      : Radius + Request.Species[Other.Species].RadiusCm * Other.Scale;
                    if (Distance < Need)
                    {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    void Grow(int32 SpeciesIndex)
    {
        const FSpecies& Species = Request.Species[SpeciesIndex];
        const FGround& Ground = Request.Ground;
        FSpeciesResult& Out = Result.Species[SpeciesIndex];
        TArray<int32> Suitable;
        for (int32 Index = 0; Index < Ground.Valid.Num(); ++Index)
        {
            const FVector2D At = Ground.Origin + FVector2D(Index % Ground.Width, Index / Ground.Width) * Ground.Cell;
            if (Ground.Valid[Index] && GroundFits(Species, Ground.Z[Index], FVector2D(SlopeDeg(Ground.Normal[Index]))) && ClearOfRoads(At, Species.RadiusCm * Species.Scale.X))
            {
                Suitable.Add(Index);
            }
        }
        Out.SuitableHa = Suitable.Num() * Ground.SampleAreaCm2() / 1e8;
        Out.Wanted = FMath::RoundToInt(Species.DensityPerHa * Out.SuitableHa);
        if (Suitable.Num() == 0)
        {
            Out.Stop = EStop::NoGround;
            return;
        }
        FRandomStream Random(Request.Seed * 7919 + SpeciesIndex * 104729 + 17);
        // Dart throwing saturates long before its darts run out: 30 per wanted instance, and never under 2000, finds the
        // room there is (Cook 1986's maximal sets are reached at about 25 throws per kept dart).
        const int32 Throws = FMath::Max(2000, 30 * Out.Wanted);
        for (int32 Throw = 0; Throw < Throws && Out.Placed < Out.Wanted; ++Throw)
        {
            if (Result.Instances.Num() >= Request.MaxInstances || ((Throw & 255) == 0 && FPlatformTime::Seconds() > Request.Deadline))
            {
                Out.Stop = EStop::Budget;
                return;
            }
            const int32 Cell = Suitable[Random.RandRange(0, Suitable.Num() - 1)];
            const FVector2D At = Ground.Origin + (FVector2D(Cell % Ground.Width, Cell / Ground.Width) + FVector2D(Random.FRand() - 0.5, Random.FRand() - 0.5)) * Ground.Cell;
            double Z = 0.0;
            FVector Normal = FVector::UpVector;
            const double Scale = FMath::Lerp(Species.Scale.X, Species.Scale.Y, static_cast<double>(Random.FRand()));
            const double Radius = Species.RadiusCm * Scale;
            const double Clump = Species.Clumping > 0.0 ? ClumpField(At, Species.ClumpSizeCm, Request.Seed + SpeciesIndex) : 1.0;
            if (Random.FRand() > (1.0 - Species.Clumping) + Species.Clumping * Clump * Clump || !Ground.Sample(At, Z, Normal) || !GroundFits(Species, Z, Ground.SlopeRange(At))
                || !ClearOfRoads(At, Radius) || !ClearOfSightlines(FVector(At, Z), Normal, Species, Scale) || !ClearOfOthers(SpeciesIndex, At, Radius))
            {
                continue;
            }
            FInstance Instance;
            Instance.Species = SpeciesIndex;
            Instance.Location = FVector(At, Z);
            Instance.Scale = Scale;
            const FQuat Yaw(FVector::UpVector, Random.FRandRange(0.0f, 2.0f * PI));
            Instance.Rotation = Species.bAlignToNormal ? FQuat::FindBetweenNormals(FVector::UpVector, Normal) * Yaw : Yaw;
            Hash.Add(At, Result.Instances.Num());
            Result.Instances.Add(Instance);
            ++Out.Placed;
        }
        Out.Stop = Out.Placed >= Out.Wanted ? EStop::Reached : EStop::Room;
    }
};
} // namespace

FResult Solve(const FRequest& Request)
{
    FSolver Solver(Request);
    Solver.Result.Species.SetNum(Request.Species.Num());
    // The largest footprint first: a tree takes its ground before the shrubs and grass fill round it.
    TArray<int32> Order;
    for (int32 Index = 0; Index < Request.Species.Num(); ++Index)
    {
        Order.Add(Index);
    }
    Order.StableSort([&](int32 A, int32 B) { return Request.Species[A].RadiusCm * Request.Species[A].Scale.Y > Request.Species[B].RadiusCm * Request.Species[B].Scale.Y; });
    for (int32 Index : Order)
    {
        Solver.Grow(Index);
    }
    return MoveTemp(Solver.Result);
}
} // namespace McpBiome
