// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Landscape/Terrain/McpTerrainCompile.h"

namespace McpTerrainCompile
{
double Noise(double X, double Y, double WavelengthCells, int32 Seed)
{
    const auto Corner = [Seed](int32 CX, int32 CY, int32 Octave)
    {
        uint32 Hash = static_cast<uint32>(CX) * 73856093u ^ static_cast<uint32>(CY) * 19349663u ^ static_cast<uint32>(Seed + Octave * 131) * 83492791u;
        Hash ^= Hash >> 13;
        Hash *= 0x5bd1e995u;
        Hash ^= Hash >> 15;
        return (Hash & 0xFFFFFF) / static_cast<double>(0xFFFFFF) * 2.0 - 1.0;
    };
    double Sum = 0.0, Norm = 0.0, Amplitude = 1.0, Wavelength = FMath::Max(WavelengthCells, 2.0);
    for (int32 Octave = 0; Octave < 4; ++Octave, Amplitude *= 0.5, Wavelength *= 0.5)
    {
        const double LX = X / Wavelength, LY = Y / Wavelength;
        const int32 X0 = FMath::FloorToInt(LX), Y0 = FMath::FloorToInt(LY);
        const double FX = FMath::SmoothStep(0.0, 1.0, LX - X0), FY = FMath::SmoothStep(0.0, 1.0, LY - Y0);
        Sum += Amplitude * FMath::Lerp(FMath::Lerp(Corner(X0, Y0, Octave), Corner(X0 + 1, Y0, Octave), FX), FMath::Lerp(Corner(X0, Y0 + 1, Octave), Corner(X0 + 1, Y0 + 1, Octave), FX), FY);
        Norm += Amplitude;
    }
    return Sum / Norm;
}

TArray<double> GradeProfile(const TArray<double>& Heights, double StepCm, double MaxGrade)
{
    TArray<double> Out = Heights;
    const double Step = StepCm * MaxGrade;
    // Forward and backward, each sample pulled to within one step of the one before it: the result never rises or falls
    // faster than the grade, and moves each sample only as far as that needs from both sides.
    for (int32 I = 1; I < Out.Num(); ++I)
    {
        Out[I] = FMath::Clamp(Out[I], Out[I - 1] - Step, Out[I - 1] + Step);
    }
    for (int32 I = Out.Num() - 2; I >= 0; --I)
    {
        Out[I] = FMath::Clamp(Out[I], Out[I + 1] - Step, Out[I + 1] + Step);
    }
    return Out;
}

TArray<FPoint2> Resample(const TArray<FPoint2>& Points, double& OutStepCells)
{
    // Samples evenly spaced by arc length, at most a cell apart, so a sample's index is its place along the line.
    double Length = 0.0;
    for (int32 Index = 1; Index < Points.Num(); ++Index)
    {
        Length += FVector2D::Distance(FVector2D(Points[Index].X, Points[Index].Y), FVector2D(Points[Index - 1].X, Points[Index - 1].Y));
    }
    const int32 Count = FMath::Max(1, FMath::CeilToInt(Length));
    OutStepCells = Length / Count;
    TArray<FPoint2> Samples;
    for (int32 Step = 0; Step <= Count && Points.Num() > 0; ++Step)
    {
        const double Want = Step * OutStepCells;
        double Walked = 0.0;
        int32 Segment = 0;
        for (; Segment + 2 < Points.Num(); ++Segment)
        {
            const double Piece = FVector2D::Distance(FVector2D(Points[Segment].X, Points[Segment].Y), FVector2D(Points[Segment + 1].X, Points[Segment + 1].Y));
            if (Walked + Piece >= Want)
            {
                break;
            }
            Walked += Piece;
        }
        const int32 Next = FMath::Min(Segment + 1, Points.Num() - 1);
        const FVector2D A(Points[Segment].X, Points[Segment].Y), B(Points[Next].X, Points[Next].Y);
        const double Piece = FVector2D::Distance(A, B);
        const FVector2D At = Piece > 0.0 ? FMath::Lerp(A, B, FMath::Clamp((Want - Walked) / Piece, 0.0, 1.0)) : A;
        Samples.Add({At.X, At.Y});
    }
    return Samples;
}

TArray<double> ChamferDistance(int32 W, int32 H, const TArray<uint8>& Seeds)
{
    // Two-pass chamfer distance (3-4 weights, in cells) from the nearest seed cell.
    TArray<double> D;
    D.Init(1e9, W * H);
    for (int32 I = 0; I < W * H; ++I)
    {
        D[I] = Seeds[I] ? 0.0 : 1e9;
    }
    const auto Relax = [&](int32 X, int32 Y, int32 DX, int32 DY, double Cost)
    {
        const int32 NX = X + DX, NY = Y + DY;
        if (NX >= 0 && NY >= 0 && NX < W && NY < H)
        {
            D[Y * W + X] = FMath::Min(D[Y * W + X], D[NY * W + NX] + Cost);
        }
    };
    for (int32 Y = 0; Y < H; ++Y)
    {
        for (int32 X = 0; X < W; ++X)
        {
            Relax(X, Y, -1, 0, 1.0); Relax(X, Y, 0, -1, 1.0); Relax(X, Y, -1, -1, 1.4142); Relax(X, Y, 1, -1, 1.4142);
        }
    }
    for (int32 Y = H - 1; Y >= 0; --Y)
    {
        for (int32 X = W - 1; X >= 0; --X)
        {
            Relax(X, Y, 1, 0, 1.0); Relax(X, Y, 0, 1, 1.0); Relax(X, Y, 1, 1, 1.4142); Relax(X, Y, -1, 1, 1.4142);
        }
    }
    return D;
}

TArray<double> HardDistance(const FSurface& Surface)
{
    return ChamferDistance(Surface.Grid.Width, Surface.Grid.Height, Surface.Hard);
}

void Restore(FSurface& Surface, double BlendCells)
{
    const int32 W = Surface.Grid.Width, H = Surface.Grid.Height;
    TArray<double>& Z = Surface.Grid.Heights;
    const TArray<double> Away = HardDistance(Surface);
    TArray<int32> Free;
    for (int32 I = 0; I < W * H; ++I)
    {
        if (Surface.Hard[I])
        {
            Z[I] = Surface.HardHeight[I];
        }
        else if (Away[I] <= BlendCells)
        {
            Free.Add(I);
        }
    }
    // The ring is a harmonic blend between the hard cells and the eroded ground round it: the smoothest join of the two.
    for (int32 Pass = 0; Pass < 300; ++Pass)
    {
        for (int32 I : Free)
        {
            const int32 X = I % W, Y = I / W;
            double Sum = 0.0;
            int32 Count = 0;
            if (X > 0) { Sum += Z[I - 1]; ++Count; }
            if (X + 1 < W) { Sum += Z[I + 1]; ++Count; }
            if (Y > 0) { Sum += Z[I - W]; ++Count; }
            if (Y + 1 < H) { Sum += Z[I + W]; ++Count; }
            Z[I] += 1.8 * (Sum / Count - Z[I]);
        }
    }
}
} // namespace McpTerrainCompile
