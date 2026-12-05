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
    void Remove(const FVector2D& At, int32 Index)
    {
        if (TArray<int32>* Held = Cells.Find(Key(At)))
        {
            Held->RemoveSingleSwap(Index);
        }
    }
};

// One species' darts: its suitable cells, its own stream, and the darts it may still throw before it gives up.
struct FClass
{
    TArray<int32> Suitable;
    FRandomStream Random;
    int64 ThrowsLeft = 0;
    bool bDone = false;
};

struct FSolver
{
    const FRequest& Request;
    FResult Result;
    FHash Hash;
    TArray<bool> Gone; // instances a later dart took the place of, dropped when the solve ends
    TArray<FClass> Classes;
    int32 Live = 0; // instances placed and not taken the place of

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

    // Same species: Spacing apart; any other: footprints apart (both radii, each at its own scale). Every live instance
    // the dart is too near goes into Near.
    void Conflicts(int32 SpeciesIndex, const FVector2D& At, double Radius, TArray<int32>& Near) const
    {
        const FSpecies& Species = Request.Species[SpeciesIndex];
        const FIntPoint Center = Hash.Key(At);
        Near.Reset();
        for (int32 DY = -1; DY <= 1; ++DY)
        {
            for (int32 DX = -1; DX <= 1; ++DX)
            {
                const TArray<int32>* Bucket = Hash.Cells.Find(Center + FIntPoint(DX, DY));
                for (int32 Each = 0; Bucket && Each < Bucket->Num(); ++Each)
                {
                    const int32 Index = (*Bucket)[Each];
                    const FInstance& Other = Result.Instances[Index];
                    const double Distance = FVector2D::Distance(At, FVector2D(Other.Location));
                    const double Need = Other.Species == SpeciesIndex ? FMath::Max(Species.SpacingCm, 2.0 * Radius)
                                                                      : Radius + Request.Species[Other.Species].RadiusCm * Other.Scale;
                    if (Distance < Need)
                    {
                        Near.Add(Index);
                    }
                }
            }
        }
    }

    double Fill(int32 SpeciesIndex) const
    {
        const FSpeciesResult& Row = Result.Species[SpeciesIndex];
        return Row.Wanted > 0 ? double(Row.Placed) / double(Row.Wanted) : 1.0;
    }

    double Footprint(int32 SpeciesIndex) const { return Request.Species[SpeciesIndex].RadiusCm * Request.Species[SpeciesIndex].Scale.Y; }

    // Wei 2010's removal: a dart that meets only instances of species with a smaller footprint, each filled at least as
    // far as its own, takes their place; anything else turns it away.
    bool MayEvict(int32 SpeciesIndex, const TArray<int32>& Near) const
    {
        for (int32 Index : Near)
        {
            const int32 Other = Result.Instances[Index].Species;
            if (Other == SpeciesIndex || Footprint(Other) >= Footprint(SpeciesIndex) || Fill(Other) < Fill(SpeciesIndex))
            {
                return false;
            }
        }
        return true;
    }

    void Begin(int32 SpeciesIndex)
    {
        const FSpecies& Species = Request.Species[SpeciesIndex];
        const FGround& Ground = Request.Ground;
        FSpeciesResult& Out = Result.Species[SpeciesIndex];
        FClass& Class = Classes[SpeciesIndex];
        for (int32 Index = 0; Index < Ground.Valid.Num(); ++Index)
        {
            const FVector2D At = Ground.Origin + FVector2D(Index % Ground.Width, Index / Ground.Width) * Ground.Cell;
            if (Ground.Valid[Index] && GroundFits(Species, Ground.Z[Index], FVector2D(SlopeDeg(Ground.Normal[Index]))) && ClearOfRoads(At, Species.RadiusCm * Species.Scale.X))
            {
                Class.Suitable.Add(Index);
            }
        }
        Out.SuitableHa = Class.Suitable.Num() * Ground.SampleAreaCm2() / 1e8;
        // In doubles and capped: a density over thousands of hectares passed int32 and wrapped.
        Out.Wanted = static_cast<int32>(FMath::Min(FMath::RoundToDouble(Species.DensityPerHa * Out.SuitableHa), 1e9));
        Class.Random.Initialize(Request.Seed * 7919 + SpeciesIndex * 104729 + 17);
        // Dart throwing saturates long before its darts run out: 30 per wanted instance, and never under 2000, finds the
        // room there is (Cook 1986's maximal sets are reached at about 25 throws per kept dart).
        Class.ThrowsLeft = FMath::Max<int64>(2000, 30 * int64(Out.Wanted));
        Class.bDone = Out.Wanted <= 0 || Class.Suitable.Num() == 0;
    }

    // One dart of a species: kept, kept in place of smaller ones, or turned away by the rule it broke.
    void Throw(int32 SpeciesIndex, TArray<int32>& Near)
    {
        const FSpecies& Species = Request.Species[SpeciesIndex];
        const FGround& Ground = Request.Ground;
        FSpeciesResult& Out = Result.Species[SpeciesIndex];
        FClass& Class = Classes[SpeciesIndex];
        --Class.ThrowsLeft;
        const int32 Cell = Class.Suitable[Class.Random.RandRange(0, Class.Suitable.Num() - 1)];
        const FVector2D At = Ground.Origin + (FVector2D(Cell % Ground.Width, Cell / Ground.Width) + FVector2D(Class.Random.FRand() - 0.5, Class.Random.FRand() - 0.5)) * Ground.Cell;
        double Z = 0.0;
        FVector Normal = FVector::UpVector;
        const double Scale = FMath::Lerp(Species.Scale.X, Species.Scale.Y, static_cast<double>(Class.Random.FRand()));
        const double Radius = Species.RadiusCm * Scale;
        const double Clump = Species.Clumping > 0.0 ? ClumpField(At, Species.ClumpSizeCm, Request.Seed + SpeciesIndex) : 1.0;
        const auto Turned = [&](ERule Rule) { ++Out.Rejected[static_cast<int32>(Rule)]; };
        if (Class.Random.FRand() > (1.0 - Species.Clumping) + Species.Clumping * Clump * Clump)
        {
            return Turned(ERule::Clumping);
        }
        if (!Ground.Sample(At, Z, Normal) || !GroundFits(Species, Z, Ground.SlopeRange(At)))
        {
            return Turned(ERule::Ground);
        }
        if (!ClearOfRoads(At, Radius))
        {
            return Turned(ERule::Roads);
        }
        if (!ClearOfSightlines(FVector(At, Z), Normal, Species, Scale))
        {
            return Turned(ERule::Sightlines);
        }
        Conflicts(SpeciesIndex, At, Radius, Near);
        if (Near.Num() > 0 && !MayEvict(SpeciesIndex, Near))
        {
            return Turned(ERule::Spacing);
        }
        for (int32 Index : Near)
        {
            const FInstance& Evicted = Result.Instances[Index];
            Hash.Remove(FVector2D(Evicted.Location), Index);
            Gone[Index] = true;
            --Live;
            --Result.Species[Evicted.Species].Placed;
            ++Result.Species[Evicted.Species].Evicted;
            Classes[Evicted.Species].bDone = false; // it has room to win back
        }
        FInstance Instance;
        Instance.Species = SpeciesIndex;
        Instance.Location = FVector(At, Z);
        Instance.Scale = Scale;
        const FQuat Yaw(FVector::UpVector, Class.Random.FRandRange(0.0f, 2.0f * PI));
        Instance.Rotation = Species.bAlignToNormal ? FQuat::FindBetweenNormals(FVector::UpVector, Normal) * Yaw : Yaw;
        Hash.Add(At, Result.Instances.Num());
        Result.Instances.Add(Instance);
        Gone.Add(false);
        ++Out.Placed;
        ++Live;
    }

    // Each dart to the species least filled so far, until every species has its density or has run out of darts.
    void Run()
    {
        TArray<int32> Near;
        for (int64 Step = 0;; ++Step)
        {
            int32 Next = INDEX_NONE;
            for (int32 Index = 0; Index < Classes.Num(); ++Index)
            {
                FClass& Class = Classes[Index];
                Class.bDone = Class.bDone || Class.Suitable.Num() == 0 || Result.Species[Index].Placed >= Result.Species[Index].Wanted || Class.ThrowsLeft <= 0;
                if (!Class.bDone && (Next == INDEX_NONE || Fill(Index) < Fill(Next)))
                {
                    Next = Index;
                }
            }
            if (Next == INDEX_NONE)
            {
                break;
            }
            if (Live >= Request.MaxInstances || ((Step & 255) == 0 && FPlatformTime::Seconds() > Request.Deadline))
            {
                return Finish(true);
            }
            Throw(Next, Near);
        }
        Finish(false);
    }

    // Short of its density with darts left: the cap or the deadline stopped it; with none left, the room ran out.
    void Finish(bool bCut)
    {
        for (int32 Index = 0; Index < Classes.Num(); ++Index)
        {
            FSpeciesResult& Row = Result.Species[Index];
            Row.Stop = Classes[Index].Suitable.Num() == 0 ? EStop::NoGround : Row.Placed >= Row.Wanted ? EStop::Reached
                     : bCut && Classes[Index].ThrowsLeft > 0 ? EStop::Budget : EStop::Room;
        }
    }
};
} // namespace

FResult Solve(const FRequest& Request)
{
    FSolver Solver(Request);
    Solver.Result.Species.SetNum(Request.Species.Num());
    Solver.Classes.SetNum(Request.Species.Num());
    for (int32 Index = 0; Index < Request.Species.Num(); ++Index)
    {
        Solver.Begin(Index);
    }
    Solver.Run();
    // The instances darts took the place of are dropped; the rest keep the order they were placed in.
    FResult Out;
    Out.Species = MoveTemp(Solver.Result.Species);
    for (int32 Index = 0; Index < Solver.Result.Instances.Num(); ++Index)
    {
        if (!Solver.Gone[Index])
        {
            Out.Instances.Add(Solver.Result.Instances[Index]);
        }
    }
    return Out;
}
} // namespace McpBiome
