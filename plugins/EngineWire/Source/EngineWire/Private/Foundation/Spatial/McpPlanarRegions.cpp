// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Spatial/McpPlanarRegions.h"

namespace McpPlanar
{
namespace
{
constexpr double RegionSameNormal = 0.99995; // about half a degree
constexpr double RegionNormalBins = 256.0;   // a bin is about 0.2 degrees, so a match is at most a few bins away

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
    FVector Normal = FVector::ZeroVector; // area-weighted sum
    double OffsetSum = 0.0;               // area-weighted
    FVector First = FVector::ZeroVector;  // the first triangle's normal and offset, which every member is matched against
    double FirstOffset = 0.0;
    double Area = 0.0;
    TArray<FVector3f> Corners;
};
} // namespace

TArray<FRegion> GroupRegions(const TArray<FVector3f>& Corners, double Tolerance, double MinArea, int32 MaxRegions)
{
    TArray<FGrowing> Growing;
    TMap<FBinKey, TArray<int32, TInlineAllocator<1>>> Bins;
    const double OffsetBin = FMath::Max(Tolerance, 1e-6);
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
        const FBinKey Key{FMath::RoundToInt(Normal.X * RegionNormalBins), FMath::RoundToInt(Normal.Y * RegionNormalBins),
                          FMath::RoundToInt(Normal.Z * RegionNormalBins), FMath::RoundToInt(Offset / OffsetBin)};
        int32 Found = INDEX_NONE;
        for (int32 Probe = 0; Probe < 81 && Found == INDEX_NONE; ++Probe)
        {
            const FBinKey Near{Key.X + Probe % 3 - 1, Key.Y + (Probe / 3) % 3 - 1, Key.Z + (Probe / 9) % 3 - 1, Key.D + Probe / 27 - 1};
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
            Bins.FindOrAdd(Key).Add(Found);
        }
        FGrowing& Region = Growing[Found];
        const double Area = 0.5 * TwiceArea;
        Region.Normal += Normal * Area;
        Region.OffsetSum += Offset * Area;
        Region.Area += Area;
        Region.Corners.Append({Corners[Index], Corners[Index + 1], Corners[Index + 2]});
    }
    Growing.RemoveAll([MinArea](const FGrowing& Region) { return Region.Area < MinArea; });
    Growing.StableSort([](const FGrowing& A, const FGrowing& B) { return A.Area > B.Area; });
    TArray<FRegion> Regions;
    for (int32 Index = 0; Index < Growing.Num() && Regions.Num() < MaxRegions; ++Index)
    {
        FGrowing& Source = Growing[Index];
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
