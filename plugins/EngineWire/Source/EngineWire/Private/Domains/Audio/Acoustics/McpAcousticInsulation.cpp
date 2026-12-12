// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"

#include "Async/ParallelFor.h"

namespace McpAcousticAnalysis
{
namespace
{
using McpAcoustic::Bands;
using McpAcousticRooms::ECell;

struct FWallFace
{
    FVector From = FVector::ZeroVector;
    FVector Direction = FVector::ZeroVector;
    double ThicknessM = 0.0;
    int32 Surface = INDEX_NONE;
};

// Level difference of a one-pole low-pass at Hz over its value at Reference Hz, in dB.
double OnePoleDb(double Hz, double Reference, double Cutoff)
{
    return 10.0 * FMath::LogX(10.0, (1.0 + FMath::Square(Hz / Cutoff)) / (1.0 + FMath::Square(Reference / Cutoff)));
}

// The cutoff whose one-pole slope best matches the level differences over the lowest band (golden-section, log Hz).
double FitCutoff(const McpAcoustic::FBands& Difference)
{
    const auto Error = [&](double LogCutoff)
    {
        double Sum = 0.0;
        for (int32 Band = 1; Band < Bands; ++Band)
        {
            Sum += FMath::Square(Difference[Band] - Difference[0] - OnePoleDb(McpAcoustic::BandHz[Band], McpAcoustic::BandHz[0], FMath::Exp(LogCutoff)));
        }
        return Sum;
    };
    const double Ratio = 0.5 * (FMath::Sqrt(5.0) - 1.0);
    double A = FMath::Loge(50.0), B = FMath::Loge(20000.0);
    double C = B - Ratio * (B - A), D = A + Ratio * (B - A);
    for (int32 Step = 0; Step < 60; ++Step)
    {
        if (Error(C) < Error(D))
        {
            B = D;
        }
        else
        {
            A = C;
        }
        C = B - Ratio * (B - A);
        D = A + Ratio * (B - A);
    }
    return FMath::Exp(0.5 * (A + B));
}
} // namespace

void Insulate(const FResult& Result, const McpAcousticTrace::FTrace& Trace, FRoomResult& Room)
{
    const McpAcousticRooms::FGrid& Grid = Result.Grid;
    const TArray<int32>& Label = Result.Segmentation.Label;
    const FIntVector Steps[6] = {FIntVector(1, 0, 0), FIntVector(-1, 0, 0), FIntVector(0, 1, 0), FIntVector(0, -1, 0), FIntVector(0, 0, 1), FIntVector(0, 0, -1)};
    const double FaceM2 = FMath::Square(Grid.Cell / 100.0);
    TArray<FWallFace> Walls;
    int32 OpenFaces = 0;
    for (const int32 Cell : Result.Segmentation.Rooms[Room.Index].Cells)
    {
        const FIntVector C = Grid.Coord(Cell);
        for (const FIntVector& Step : Steps)
        {
            FIntVector N = C + Step;
            if (!Grid.Inside(N.X, N.Y, N.Z))
            {
                ++OpenFaces;
                continue;
            }
            const int32 Next = Grid.Index(N.X, N.Y, N.Z);
            if (Grid.Cells[Next] != ECell::Solid)
            {
                OpenFaces += Label[Next] != Room.Index ? 1 : 0;
                continue;
            }
            int32 Thick = 0;
            while (Grid.Inside(N.X, N.Y, N.Z) && Grid.Cells[Grid.Index(N.X, N.Y, N.Z)] == ECell::Solid)
            {
                ++Thick;
                N += Step;
            }
            if (Grid.Inside(N.X, N.Y, N.Z)) // a wall with air beyond it (solid to the region's edge is ground or rock)
            {
                FWallFace& Face = Walls.AddDefaulted_GetRef();
                Face.From = Grid.Centre(Cell);
                Face.Direction = Grid.Frame.TransformVectorNoScale(FVector(Step));
                Face.ThicknessM = Thick * Grid.Cell / 100.0;
            }
        }
    }
    ParallelFor(Walls.Num(), [&](int32 I)
    {
        McpAcousticTrace::FHit Hit;
        Walls[I].Surface = Trace(Walls[I].From, Walls[I].Direction, 2.0 * Grid.Cell, Hit) ? Hit.Surface : INDEX_NONE;
    });
    Room.OpenAreaM2 = OpenFaces * FaceM2;
    Room.WallAreaM2 = Walls.Num() * FaceM2;
    McpAcoustic::FBands Transmitted = McpAcoustic::FBands::All(Room.OpenAreaM2);
    for (const FWallFace& Face : Walls)
    {
        const double Density = Face.Surface != INDEX_NONE ? Result.Surfaces[Face.Surface].DensityKgM3 : 1200.0;
        const double Mass = Density * Face.ThicknessM;
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            const double Loss = FMath::Max(0.0, 20.0 * FMath::LogX(10.0, Mass * McpAcoustic::BandHz[Band]) - 47.0); // field-incidence mass law
            Transmitted[Band] += FaceM2 * FMath::Pow(10.0, -Loss / 10.0);
        }
    }
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        const double T30 = Room.Iso.T30[Band] > 0.0 ? Room.Iso.T30[Band] : Room.Target.T30Mid;
        const double Absorption = T30 > 0.0 ? 0.161 * Room.VolumeM3 / T30 : Room.SurfaceM2; // Sabine's equivalent area
        Room.LevelDifferenceDb[Band] = Transmitted[Band] > 0.0 ? FMath::Clamp(10.0 * FMath::LogX(10.0, Absorption / Transmitted[Band]), 0.0, 120.0) : 120.0;
    }
    FitExterior(Room);
}

void FitExterior(FRoomResult& Room)
{
    // The low-pass already takes its own loss at 125 Hz: the volume makes up only the rest of that band's difference.
    Room.ExteriorLpfHz = FitCutoff(Room.LevelDifferenceDb);
    const double FilterDb = OnePoleDb(McpAcoustic::BandHz[0], 0.0, Room.ExteriorLpfHz);
    const double Gain = FMath::Pow(10.0, -(Room.LevelDifferenceDb[0] - FilterDb) / 20.0);
    if (Gain > 1.0)
    {
        Room.Notes.Add(FString::Printf(TEXT("the exterior volume would need %.2f beside a %.0f Hz low-pass, past the engine's 1.0"), Gain, Room.ExteriorLpfHz));
    }
    Room.ExteriorVolume = FMath::Min(Gain, 1.0);
}
} // namespace McpAcousticAnalysis
