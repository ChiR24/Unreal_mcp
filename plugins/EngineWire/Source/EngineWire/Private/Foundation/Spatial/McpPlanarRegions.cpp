// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Spatial/McpPlanarRegions.h"

namespace McpPlanar
{
namespace
{
constexpr double RegionSameNormal = 0.99995; // about half a degree
// Two such normals lie at most this far apart along an axis, and a bin is four times as wide, as is one of offsets by the
// tolerance: what a triangle can match lies in one bin an axis or two, five in all as a rule, where bins as fine as the
// tolerance take 81 looks a triangle.
constexpr double RegionNormalReach = 0.0101;
constexpr double RegionBinReaches = 4.0;

struct FBinKey
{
    int32 X = 0, Y = 0, Z = 0, D = 0;
    bool operator==(const FBinKey& Other) const { return X == Other.X && Y == Other.Y && Z == Other.Z && D == Other.D; }
    // The int32 hashes are named from the global namespace (see McpExplore::FCellKey).
    friend uint32 GetTypeHash(const FBinKey& Key)
    {
        return HashCombine(HashCombine(::GetTypeHash(Key.X), ::GetTypeHash(Key.Y)), HashCombine(::GetTypeHash(Key.Z), ::GetTypeHash(Key.D)));
    }
};

struct FGrowing
{
    FVector First = FVector::ZeroVector;  // the first triangle's normal and offset, which every member is matched against
    double FirstOffset = 0.0;
    FVector Normal = FVector::ZeroVector; // area-weighted sum
    double OffsetSum = 0.0;               // area-weighted
    double Area = 0.0;
    TArray<FVector3f> Corners;
};
} // namespace

TArray<FRegion> GroupRegions(const TArray<FVector3f>& Corners, double Tolerance, double MinArea, int32 MaxRegions)
{
    TArray<FGrowing> Growing;
    TMap<FBinKey, TArray<int32, TInlineAllocator<1>>> Bins;
    const FVector4 PerBin(FVector(1.0 / (RegionBinReaches * RegionNormalReach)), 1.0 / (RegionBinReaches * FMath::Max(Tolerance, 1e-6)));
    const auto BinsAt = [](const FVector4& At, double Shift)
    {
        return FBinKey{FMath::FloorToInt32(At.X + Shift), FMath::FloorToInt32(At.Y + Shift), FMath::FloorToInt32(At.Z + Shift), FMath::FloorToInt32(At.W + Shift)};
    };
    for (int32 Index = 0; Index + 2 < Corners.Num(); Index += 3)
    {
        const FVector A(Corners[Index]), B(Corners[Index + 1]), C(Corners[Index + 2]);
        // Unreal draws a triangle's front where its corners run clockwise, so (C - A) x (B - A) points out of it.
        const FVector Cross = FVector::CrossProduct(C - A, B - A);
        const double TwiceArea = Cross.Size();
        if (TwiceArea < 1e-8)
        {
            continue; // a sliver draws nothing
        }
        const FVector Normal = Cross / TwiceArea;
        const double Offset = FVector::DotProduct(Normal, A);
        const FVector4 At = FVector4(Normal, Offset) * PerBin;
        const FBinKey Low = BinsAt(At, -1.0 / RegionBinReaches), High = BinsAt(At, 1.0 / RegionBinReaches);
        int32 Found = INDEX_NONE;
        for (int32 Probe = 0; Probe < 16 && Found == INDEX_NONE; ++Probe)
        {
            if (((Probe & 1) && Low.X == High.X) || ((Probe & 2) && Low.Y == High.Y) || ((Probe & 4) && Low.Z == High.Z) || ((Probe & 8) && Low.D == High.D))
            {
                continue; // both ends lie in one bin along that axis
            }
            const FBinKey Near{(Probe & 1) ? High.X : Low.X, (Probe & 2) ? High.Y : Low.Y, (Probe & 4) ? High.Z : Low.Z, (Probe & 8) ? High.D : Low.D};
            if (const TArray<int32, TInlineAllocator<1>>* InBin = Bins.Find(Near))
            {
                for (const int32 Candidate : *InBin)
                {
                    const FGrowing& Region = Growing[Candidate];
                    if (FVector::DotProduct(Region.First, Normal) >= RegionSameNormal &&
                        FMath::Abs(Region.FirstOffset - Offset) <= Tolerance)
                    {
                        Found = Candidate;
                        break;
                    }
                }
            }
        }
        if (Found == INDEX_NONE)
        {
            Found = Growing.AddDefaulted();
            Growing[Found].First = Normal;
            Growing[Found].FirstOffset = Offset;
            Bins.FindOrAdd(BinsAt(At, 0.0)).Add(Found);
        }
        FGrowing& Region = Growing[Found];
        const double Area = 0.5 * TwiceArea;
        Region.Normal += Normal * Area;
        Region.OffsetSum += Offset * Area;
        Region.Area += Area;
        Region.Corners.Append({Corners[Index], Corners[Index + 1], Corners[Index + 2]});
    }
    // The largest first, sorted by number: a curved mesh has a region a triangle, and a stable sort that moved 180,000 of them
    // about held the editor for 17 seconds.
    TArray<TPair<double, int32>> Largest;
    for (int32 Index = 0; Index < Growing.Num(); ++Index)
    {
        if (Growing[Index].Area >= MinArea)
        {
            Largest.Emplace(-Growing[Index].Area, Index);
        }
    }
    Largest.Sort();
    TArray<FRegion> Regions;
    for (int32 Index = 0; Index < Largest.Num() && Regions.Num() < MaxRegions; ++Index)
    {
        FGrowing& Source = Growing[Largest[Index].Value];
        FRegion& Region = Regions.AddDefaulted_GetRef();
        Region.Normal = FVector3f(Source.Normal.GetSafeNormal());
        Region.Offset = float(Source.OffsetSum / Source.Area);
        Region.Area = Source.Area;
        Region.Corners = MoveTemp(Source.Corners);
        for (const FVector3f& Corner : Region.Corners)
        {
            Region.Box += Corner;
        }
    }
    return Regions;
}
} // namespace McpPlanar
