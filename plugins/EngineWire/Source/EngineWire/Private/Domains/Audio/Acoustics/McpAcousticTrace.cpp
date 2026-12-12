// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticTrace.h"
#include "Domains/Audio/Acoustics/McpAcousticImages.h"

#include "Async/ParallelFor.h"
#include "Math/RandomStream.h"
#include "Misc/ScopeLock.h"

namespace McpAcousticTrace
{
namespace
{
using McpAcoustic::Bands;
using McpAcoustic::FBands;
constexpr double TraceFloor = 1e-7;       // a ray is followed until every band is 70 dB down
constexpr int32 TraceChunks = 16;

FVector Fibonacci(int32 Index, int32 Count)
{
    const double Z = 1.0 - (2.0 * Index + 1.0) / Count;
    const double Radius = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
    const double Angle = DOUBLE_PI * (3.0 - FMath::Sqrt(5.0)) * Index;
    return FVector(Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle), Z);
}

FVector Lambert(const FVector& Normal, FRandomStream& Random)
{
    const double U = Random.FRand(), V = Random.FRand();
    FVector Tangent, Bitangent;
    Normal.FindBestAxisVectors(Tangent, Bitangent);
    return (Tangent * FMath::Sqrt(U) * FMath::Cos(2.0 * DOUBLE_PI * V) + Bitangent * FMath::Sqrt(U) * FMath::Sin(2.0 * DOUBLE_PI * V) +
            Normal * FMath::Sqrt(1.0 - U)).GetSafeNormal();
}

FBands AirOver(const FBands& PerCm, double Cm)
{
    FBands Out;
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        Out[Band] = FMath::Pow(PerCm[Band], Cm);
    }
    return Out;
}

void AddScaled(FBands& Into, const FBands& Energy, const FBands& Scale, double Weight)
{
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        Into[Band] += Energy[Band] * Scale[Band] * Weight;
    }
}

} // namespace

TArray<FResponse> Run(const TArray<McpAcoustic::FSurface>& Surfaces, const FTrace& Trace, const FVector& Source,
                      const TArray<FVector>& Receivers, const FSettings& Settings)
{
    const FBands AirPerCm = McpAcoustic::AirEnergyPerCm(Settings.TemperatureC, Settings.HumidityPct);
    const int32 BinCount = FMath::CeilToInt(Settings.MaxSeconds / Settings.BinSeconds);
    const double Radius = Settings.ReceiverRadius, MeanChord = 4.0 * Radius / 3.0;
    const int32 Rays = FMath::Max(1, Settings.Rays);
    TArray<TArray<FResponse>> Parts;
    Parts.SetNum(TraceChunks);
    TArray<McpAcousticImages::FCandidates> Candidates;
    Candidates.SetNum(TraceChunks);
    ParallelFor(TraceChunks, [&](int32 Chunk)
    {
        TArray<FResponse>& Local = Parts[Chunk];
        Local.SetNum(Receivers.Num());
        for (FResponse& Response : Local)
        {
            Response.Late.SetNum(BinCount);
            Response.LateLeft.SetNum(BinCount);
        }
        for (int32 Ray = Chunk; Ray < Rays; Ray += TraceChunks)
        {
            FRandomStream Random(int32(Settings.Seed * 7919u + uint32(Ray)));
            FVector From = Source, Direction = Fibonacci(Ray, Rays);
            FBands Energy = FBands::All(1.0 / Rays);
            double Path = 0.0;
            int32 Order = 0;
            bool bDiffuse = false, bLegDiffuse = false;
            TArray<McpAcousticImages::FPlane, TInlineAllocator<4>> Seen;
            FString Key;
            while (true)
            {
                FHit Hit;
                const bool bHit = Trace(From, Direction, Settings.Reach, Hit);
                const double Leg = bHit ? Hit.Distance : Settings.Reach;
                if (Order > 0 && !bLegDiffuse && (bDiffuse || Order > Settings.ImageOrder))
                {
                    for (int32 R = 0; R < Receivers.Num(); ++R)
                    {
                        const FVector ToReceiver = Receivers[R] - From;
                        const double Along = FVector::DotProduct(ToReceiver, Direction);
                        const double Off = ToReceiver.SizeSquared() - Along * Along;
                        if (Along < 0.0 || Along > Leg || Off >= Radius * Radius)
                        {
                            continue;
                        }
                        const int32 Bin = int32((Path + Along) / McpAcoustic::SpeedOfSound / Settings.BinSeconds);
                        if (Bin < BinCount)
                        {
                            const double Weight = 2.0 * FMath::Sqrt(Radius * Radius - Off) / MeanChord;
                            const FBands Air = AirOver(AirPerCm, Along); // Energy holds the air's loss up to this leg's start
                            AddScaled(Local[R].Late[Bin], Energy, Air, Weight);
                            if (Direction.Y > 0.0) // it arrives from the receiver's left (-Y) side
                            {
                                AddScaled(Local[R].LateLeft[Bin], Energy, Air, Weight);
                            }
                        }
                    }
                }
                if (!bHit)
                {
                    for (FResponse& Response : Local)
                    {
                        AddScaled(Response.Escaped, Energy, FBands::All(1.0), 1.0);
                    }
                    break;
                }
                if (Order > 0)
                {
                    Local[0].MeanFreePathCm += Leg;
                    ++Local[0].Segments;
                }
                const FVector Point = From + Direction * Hit.Distance;
                Path += Leg;
                ++Order;
                if (Order <= Settings.ImageOrder)
                {
                    Seen.Add({Hit.Normal, FVector::DotProduct(Hit.Normal, Point)});
                    Key += McpAcousticImages::PlaneKey(Hit.Normal, Point) + TEXT("|");
                    Candidates[Chunk].FindOrAdd(Key) = TArray<McpAcousticImages::FPlane>(Seen);
                }
                const FBands Air = AirOver(AirPerCm, Leg);
                const McpAcoustic::FSurface& Surface = Surfaces[Hit.Surface];
                for (int32 Band = 0; Band < Bands; ++Band)
                {
                    Energy[Band] *= Air[Band] * (1.0 - Surface.Absorption[Band]);
                }
                // Diffuse rain: the scattered share leaves the surface by Lambert's law, so the part of it that
                // reaches each receiver it can see is known exactly (cos theta over pi of the sphere's solid angle).
                const FVector Leave = Point + Hit.Normal * McpAcousticImages::StepOff;
                for (int32 R = 0; R < Receivers.Num() && Surface.Scattering > 0.0; ++R)
                {
                    const FVector ToReceiver = Receivers[R] - Leave;
                    const double Distance = ToReceiver.Size();
                    if (Distance <= Radius)
                    {
                        continue;
                    }
                    const FVector Toward = ToReceiver / Distance;
                    const double Cos = FVector::DotProduct(Hit.Normal, Toward);
                    FHit Block;
                    if (Cos <= 0.0 || Trace(Leave, Toward, Distance - Radius, Block))
                    {
                        continue;
                    }
                    const int32 Bin = int32((Path + Distance) / McpAcoustic::SpeedOfSound / Settings.BinSeconds);
                    if (Bin >= BinCount)
                    {
                        continue;
                    }
                    const double SolidAngle = 2.0 * DOUBLE_PI * (1.0 - FMath::Sqrt(1.0 - FMath::Square(Radius / Distance)));
                    const double Share = Surface.Scattering * Cos * SolidAngle / DOUBLE_PI;
                    const FBands RainAir = AirOver(AirPerCm, Distance);
                    AddScaled(Local[R].Late[Bin], Energy, RainAir, Share);
                    if (Toward.Y > 0.0) // it arrives from the receiver's left (-Y) side
                    {
                        AddScaled(Local[R].LateLeft[Bin], Energy, RainAir, Share);
                    }
                }
                if (Energy.Max() * Rays < TraceFloor || Path / McpAcoustic::SpeedOfSound > Settings.MaxSeconds)
                {
                    break;
                }
                From = Leave;
                bLegDiffuse = Random.FRand() < Surface.Scattering;
                if (bLegDiffuse)
                {
                    Direction = Lambert(Hit.Normal, Random);
                    bDiffuse = true;
                }
                else
                {
                    Direction = Direction - 2.0 * FVector::DotProduct(Direction, Hit.Normal) * Hit.Normal;
                }
            }
        }
    });

    TArray<FResponse> Out;
    Out.SetNum(Receivers.Num());
    McpAcousticImages::FCandidates Images;
    double FreePath = 0.0;
    int32 Segments = 0;
    for (int32 Chunk = 0; Chunk < TraceChunks; ++Chunk)
    {
        Images.Append(Candidates[Chunk]);
        FreePath += Parts[Chunk][0].MeanFreePathCm;
        Segments += Parts[Chunk][0].Segments;
    }
    for (int32 R = 0; R < Receivers.Num(); ++R)
    {
        FResponse& Response = Out[R];
        Response.BinSeconds = Settings.BinSeconds;
        Response.Late.SetNum(BinCount);
        Response.LateLeft.SetNum(BinCount);
        for (int32 Chunk = 0; Chunk < TraceChunks; ++Chunk)
        {
            const FResponse& Part = Parts[Chunk][R];
            for (int32 Bin = 0; Bin < BinCount; ++Bin)
            {
                AddScaled(Response.Late[Bin], Part.Late[Bin], FBands::All(1.0), 1.0);
                AddScaled(Response.LateLeft[Bin], Part.LateLeft[Bin], FBands::All(1.0), 1.0);
            }
            AddScaled(Response.Escaped, Part.Escaped, FBands::All(1.0), 1.0);
        }
        Response.MeanFreePathCm = Segments > 0 ? FreePath / Segments : 0.0;
        Response.Segments = Segments;
        const FVector ToSource = Source - Receivers[R];
        const double Distance = FMath::Max(ToSource.Size(), 1.0);
        FHit Block;
        Response.DirectSeconds = Distance / McpAcoustic::SpeedOfSound;
        Response.bDirectHeard = !Trace(Receivers[R], ToSource / Distance, Distance, Block) || Block.Distance >= Distance - 2.0;
        const FBands Air = AirOver(AirPerCm, Distance);
        const double Spread = Radius * Radius / (4.0 * Distance * Distance);
        Response.DirectAtMetre = Radius * Radius / (4.0 * 100.0 * 100.0);
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            Response.DirectEnergy[Band] = Response.bDirectHeard ? Spread * Air[Band] : 0.0;
        }
        Response.Images = McpAcousticImages::Validate(Surfaces, Trace, Source, Receivers[R], Images, AirPerCm, Radius);
    }
    return Out;
}
} // namespace McpAcousticTrace
