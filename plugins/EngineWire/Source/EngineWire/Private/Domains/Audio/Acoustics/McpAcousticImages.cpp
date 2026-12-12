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

constexpr double SameBounceCm = 5.0; // bounce points this close are one reflection seen through two plane keys

using FBounces = TArray<FVector, TInlineAllocator<4>>;

// One image source path back from the receiver through the planes, last plane first; false when blocked or missed.
// OutBounces are where it meets each plane, in that order.
bool ImagePath(const TArray<McpAcoustic::FSurface>& Surfaces, const FTrace& Trace, const FVector& Source, const FVector& Receiver,
               const TArray<FPlane>& Planes, FReflection& Out, double& OutLength, FBounces& OutBounces)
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
        OutBounces.Add(From + Direction * T);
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
    TArray<FBounces> Kept; // where each of Out meets its planes
    for (const TPair<FString, TArray<FPlane>>& Candidate : Candidates)
    {
        FReflection Reflection;
        double Length = 0.0;
        FBounces Bounces;
        // A path its surfaces leave silent (all of it scattered or absorbed) is no specular reflection: it neither sounds
        // nor stands for the room's first reflection.
        if (!ImagePath(Surfaces, Trace, Source, Receiver, Candidate.Value, Reflection, Length, Bounces) || Reflection.Energy.Max() <= 0.0)
        {
            continue;
        }
        // Plane keys a little apart can name one wall: one reflection per path, the same bounce points in the same order.
        // Two reflectors met at other points are two reflections, whatever their lengths and arrivals.
        const bool bSeen = Kept.ContainsByPredicate([&Bounces](const FBounces& Other)
        {
            for (int32 K = 0; K < Bounces.Num() && Other.Num() == Bounces.Num(); ++K)
            {
                if (FVector::Dist(Other[K], Bounces[K]) > SameBounceCm)
                {
                    return false;
                }
            }
            return Other.Num() == Bounces.Num();
        });
        if (bSeen)
        {
            continue;
        }
        Kept.Add(Bounces);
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
