// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticImages.h"

namespace McpAcousticImages
{
namespace
{
using McpAcoustic::Bands;
using McpAcoustic::FBands;
using McpAcousticTrace::FHit;
using McpAcousticTrace::FReflection;
using McpAcousticTrace::FTrace;

// One image source path back from the receiver through the planes, last plane first; false when blocked or missed.
bool ImagePath(const TArray<McpAcoustic::FSurface>& Surfaces, const FTrace& Trace, const FVector& Source, const FVector& Receiver,
               const TArray<FPlane>& Planes, FReflection& Out, double& OutLength)
{
    TArray<FVector, TInlineAllocator<4>> Images;
    Images.Add(Source);
    for (const FPlane& Plane : Planes)
    {
        const FVector& Last = Images.Last();
        Images.Add(Last - 2.0 * (FVector::DotProduct(Plane.Normal, Last) - Plane.D) * Plane.Normal);
    }
    FBands Kept = FBands::All(1.0);
    FVector From = Receiver;
    for (int32 K = Planes.Num(); K >= 1; --K)
    {
        const FPlane& Plane = Planes[K - 1];
        const FVector Direction = (Images[K] - From).GetSafeNormal();
        const double Denominator = FVector::DotProduct(Plane.Normal, Direction);
        if (FMath::Abs(Denominator) < 1e-6)
        {
            return false;
        }
        const double T = (Plane.D - FVector::DotProduct(Plane.Normal, From)) / Denominator;
        FHit Hit;
        if (T <= 1.0 || !Trace(From, Direction, T + 5.0, Hit) || FMath::Abs(Hit.Distance - T) > 3.0 ||
            FMath::Abs(FVector::DotProduct(Hit.Normal, Plane.Normal)) < 0.995)
        {
            return false;
        }
        if (K == Planes.Num())
        {
            Out.Arrival = Direction;
        }
        const McpAcoustic::FSurface& Surface = Surfaces[Hit.Surface];
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            Kept[Band] *= (1.0 - Surface.Absorption[Band]) * (1.0 - Surface.Scattering);
        }
        From = From + Direction * T + Hit.Normal * StepOff;
    }
    const FVector ToSource = Source - From;
    const double Gap = ToSource.Size();
    FHit Block;
    if (Gap > 1.0 && Trace(From, ToSource / Gap, Gap, Block) && Block.Distance < Gap - 2.0)
    {
        return false;
    }
    OutLength = (Images.Last() - Receiver).Size();
    Out.Order = Planes.Num();
    Out.Energy = Kept;
    return true;
}
} // namespace

FString PlaneKey(const FVector& Normal, const FVector& Point)
{
    return FString::Printf(TEXT("%lld,%lld,%lld,%lld"), static_cast<int64>(FMath::RoundToInt(Normal.X * 500.0)),
                           static_cast<int64>(FMath::RoundToInt(Normal.Y * 500.0)), static_cast<int64>(FMath::RoundToInt(Normal.Z * 500.0)),
                           static_cast<int64>(FMath::RoundToInt(FVector::DotProduct(Normal, Point))));
}

TArray<FReflection> Validate(const TArray<McpAcoustic::FSurface>& Surfaces, const FTrace& Trace, const FVector& Source, const FVector& Receiver,
                             const FCandidates& Candidates, const FBands& AirPerCm, double Radius)
{
    TArray<FReflection> Out;
    for (const TPair<FString, TArray<FPlane>>& Candidate : Candidates)
    {
        FReflection Reflection;
        double Length = 0.0;
        if (!ImagePath(Surfaces, Trace, Source, Receiver, Candidate.Value, Reflection, Length))
        {
            continue;
        }
        // Plane keys a little apart can name one wall: one reflection per path (length and arrival).
        const bool bSeen = Out.ContainsByPredicate([&](const FReflection& Other)
        {
            return FMath::Abs(Other.Seconds * McpAcoustic::SpeedOfSound - Length) < 1.0 && FVector::DotProduct(Other.Arrival, Reflection.Arrival) > 0.999;
        });
        if (bSeen)
        {
            continue;
        }
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            Reflection.Energy[Band] *= Radius * Radius / (4.0 * Length * Length) * FMath::Pow(AirPerCm[Band], Length);
        }
        Reflection.Seconds = Length / McpAcoustic::SpeedOfSound;
        Out.Add(Reflection);
    }
    Out.Sort([](const FReflection& L, const FReflection& R) { return L.Seconds < R.Seconds; });
    return Out;
}
} // namespace McpAcousticImages
