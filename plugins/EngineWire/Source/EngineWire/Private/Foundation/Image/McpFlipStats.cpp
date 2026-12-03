// Copyright (c) 2025 EngineWire Contributors
//
// What a FLIP error map says (McpFlip.h): the paper's summary statistics, percentiles, the magma picture of the map, and
// the connected regions where the error is.

#include "Foundation/Image/McpFlip.h"

#include "Foundation/Image/McpFlipMagma.h"
#include "Foundation/Solvers/McpUnionFind.h"

namespace McpFlip
{
double Percentile(const TArray<float>& Error, double P)
{
    if (Error.Num() == 0)
    {
        return 0.0;
    }
    TArray<float> Sorted = Error;
    Sorted.Sort();
    const double At = FMath::Clamp(P, 0.0, 1.0) * double(Sorted.Num() - 1);
    const int32 Low = int32(FMath::FloorToDouble(At));
    const int32 High = FMath::Min(Low + 1, Sorted.Num() - 1);
    return FMath::Lerp(double(Sorted[Low]), double(Sorted[High]), At - Low);
}

double FractionAbove(const TArray<float>& Error, float Threshold)
{
    int32 Count = 0;
    for (const float Value : Error)
    {
        Count += Value > Threshold ? 1 : 0;
    }
    return Error.Num() > 0 ? double(Count) / Error.Num() : 0.0;
}

FStats Summarize(const TArray<float>& Error)
{
    FStats Stats;
    Stats.Histogram.Init(0, 100);
    if (Error.Num() == 0)
    {
        return Stats;
    }
    TArray<float> Sorted = Error;
    Sorted.Sort();
    double Total = 0.0;
    for (const float Value : Sorted)
    {
        Total += Value;
        ++Stats.Histogram[FMath::Clamp(int32(FMath::FloorToDouble(Value * 100.0)), 0, 99)];
    }
    Stats.Mean = Total / Sorted.Num();
    Stats.Min = Sorted[0];
    Stats.Max = Sorted.Last();
    const auto Plain = [&Sorted](double P) {
        const double At = P * double(Sorted.Num() - 1);
        const int32 Low = int32(FMath::FloorToDouble(At));
        return FMath::Lerp(double(Sorted[Low]), double(Sorted[FMath::Min(Low + 1, Sorted.Num() - 1)]), At - Low);
    };
    Stats.P95 = Plain(0.95);
    Stats.P99 = Plain(0.99);
    // Weighted quantiles: the error value below which the given share of the total error lies.
    const double Targets[3] = {0.25, 0.5, 0.75};
    double* Outs[3] = {&Stats.WeightedFirstQuartile, &Stats.WeightedMedian, &Stats.WeightedThirdQuartile};
    double Running = 0.0;
    int32 Next = 0;
    for (int32 Index = 0; Index < Sorted.Num() && Next < 3; ++Index)
    {
        Running += Sorted[Index];
        while (Next < 3 && Total > 0.0 && Running >= Targets[Next] * Total)
        {
            *Outs[Next++] = Sorted[Index];
        }
    }
    return Stats;
}

TArray<FColor> Magma(const TArray<float>& Error)
{
    const uint8_t(&Table)[256][3] = McpFlipKernel::Magma();
    TArray<FColor> Out;
    Out.SetNumUninitialized(Error.Num());
    for (int32 Index = 0; Index < Error.Num(); ++Index)
    {
        const int32 Entry = FMath::Clamp(int32(FMath::RoundToDouble(Error[Index] * 255.0)), 0, 255);
        Out[Index] = FColor(Table[Entry][0], Table[Entry][1], Table[Entry][2], 255);
    }
    return Out;
}

TArray<FRegion> Regions(const TArray<float>& Error, const FIntPoint& Size, float Threshold, int32 MaxRegions, int32 MinPixels, int32* OutFound)
{
    TArray<FRegion> Out;
    if (Error.Num() != Size.X * Size.Y || Error.Num() == 0)
    {
        return Out;
    }
    TArray<int32> Parent;
    Parent.SetNumUninitialized(Error.Num());
    for (int32 Index = 0; Index < Error.Num(); ++Index)
    {
        Parent[Index] = Index;
    }
    const auto Hot = [&](int32 Index) { return Error[Index] > Threshold; };
    for (int32 Y = 0; Y < Size.Y; ++Y)
    {
        for (int32 X = 0; X < Size.X; ++X)
        {
            const int32 Index = Y * Size.X + X;
            if (!Hot(Index))
            {
                continue;
            }
            if (X > 0 && Hot(Index - 1))
            {
                Parent[McpUnionFindRoot(Parent, Index)] = McpUnionFindRoot(Parent, Index - 1);
            }
            if (Y > 0 && Hot(Index - Size.X))
            {
                const int32 A = McpUnionFindRoot(Parent, Index), B = McpUnionFindRoot(Parent, Index - Size.X);
                if (A != B)
                {
                    Parent[A] = B;
                }
            }
        }
    }
    TMap<int32, FRegion> ByRoot;
    for (int32 Index = 0; Index < Error.Num(); ++Index)
    {
        if (!Hot(Index))
        {
            continue;
        }
        const FIntPoint At(Index % Size.X, Index / Size.X);
        FRegion* Region = ByRoot.Find(McpUnionFindRoot(Parent, Index));
        if (!Region)
        {
            Region = &ByRoot.Add(McpUnionFindRoot(Parent, Index));
            Region->Box = FIntRect(At, At + FIntPoint(1, 1));
            Region->Peak = At;
        }
        Region->Box.Min = Region->Box.Min.ComponentMin(At);
        Region->Box.Max = Region->Box.Max.ComponentMax(At + FIntPoint(1, 1));
        ++Region->Pixels;
        Region->ErrorMass += Error[Index];
        if (Error[Index] > Region->MaxError)
        {
            Region->MaxError = Error[Index];
            Region->Peak = At;
        }
    }
    for (TPair<int32, FRegion>& Pair : ByRoot)
    {
        if (Pair.Value.Pixels >= MinPixels)
        {
            Pair.Value.MeanError = Pair.Value.ErrorMass / Pair.Value.Pixels;
            Out.Add(Pair.Value);
        }
    }
    Out.Sort([](const FRegion& A, const FRegion& B) { return A.ErrorMass > B.ErrorMass; });
    if (OutFound) *OutFound = Out.Num(); // every region found, so a caller can say how many were cut (regionsTruncated)
    if (Out.Num() > MaxRegions)
    {
        Out.SetNum(MaxRegions);
    }
    return Out;
}
} // namespace McpFlip
