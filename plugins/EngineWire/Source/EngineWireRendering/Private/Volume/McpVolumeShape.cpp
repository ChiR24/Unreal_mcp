// Copyright (c) 2025 EngineWire Contributors
//
// The procedural volumes make_sparse_volume writes. Both are shaped by fractal value noise (four octaves of smoothed
// lattice noise): a plume is a column that rises from its base and widens as it climbs, its billows carried upward
// frame by frame and its top reaching the volume's ceiling on the last frame; a cloud is a flattened ellipsoid eroded
// by the noise, with a flat base. Voxels thinner than 3% are left empty, so the texture stays sparse.

#include "Volume/McpVolume.h"

#include "Async/ParallelFor.h"

namespace McpVolume
{
namespace
{
float Hash(int32 X, int32 Y, int32 Z, int32 Seed)
{
	uint32 Value = static_cast<uint32>(X) * 73856093u ^ static_cast<uint32>(Y) * 19349663u ^ static_cast<uint32>(Z) * 83492791u ^ static_cast<uint32>(Seed) * 2654435761u;
	Value ^= Value >> 13;
	Value *= 0x5bd1e995u;
	Value ^= Value >> 15;
	return static_cast<float>(Value & 0xffffff) / static_cast<float>(0xffffff);
}

float Noise(const FVector3f& At, int32 Seed)
{
	const FVector3f Cell(FMath::FloorToFloat(At.X), FMath::FloorToFloat(At.Y), FMath::FloorToFloat(At.Z));
	const FVector3f Part = At - Cell;
	const FVector3f Weight(Part.X * Part.X * (3.f - 2.f * Part.X), Part.Y * Part.Y * (3.f - 2.f * Part.Y), Part.Z * Part.Z * (3.f - 2.f * Part.Z));
	const int32 X = static_cast<int32>(Cell.X), Y = static_cast<int32>(Cell.Y), Z = static_cast<int32>(Cell.Z);
	float Plane[2];
	for (int32 Dz = 0; Dz < 2; ++Dz)
	{
		const float Low = FMath::Lerp(Hash(X, Y, Z + Dz, Seed), Hash(X + 1, Y, Z + Dz, Seed), Weight.X);
		const float High = FMath::Lerp(Hash(X, Y + 1, Z + Dz, Seed), Hash(X + 1, Y + 1, Z + Dz, Seed), Weight.X);
		Plane[Dz] = FMath::Lerp(Low, High, Weight.Y);
	}
	return FMath::Lerp(Plane[0], Plane[1], Weight.Z);
}

// Four octaves, 0 to 1 around 0.5.
float Fractal(FVector3f At, int32 Seed)
{
	float Sum = 0.f, Amplitude = 0.5f;
	for (int32 Octave = 0; Octave < 4; ++Octave)
	{
		Sum += Amplitude * Noise(At, Seed + Octave * 101);
		At *= 2.03f;
		Amplitude *= 0.5f;
	}
	return Sum / 0.9375f;
}

float Plume(const FVector3f& At, float Time, int32 Seed)
{
	const float Top = 0.2f + 0.78f * Time;
	const float Radius = 0.07f + 0.28f * At.Z;
	const FVector2f Centre(0.5f + 0.06f * FMath::Sin(6.f * At.Z + 3.f * Time), 0.5f + 0.06f * FMath::Cos(5.f * At.Z + 2.f * Time));
	const float Across = FVector2f(At.X - Centre.X, At.Y - Centre.Y).Size() / Radius;
	const float Billow = Fractal(FVector3f(At.X * 5.f, At.Y * 5.f, (At.Z - 0.6f * Time) * 5.f), Seed);
	const float Edge = 1.f - FMath::SmoothStep(0.f, 1.f, Across + 0.6f * (Billow - 0.5f));
	const float Cap = 1.f - FMath::SmoothStep(Top - 0.12f, Top, At.Z);
	return Edge * Cap * (0.4f + 0.9f * Billow) * (1.f - 0.5f * At.Z);
}

float Cloud(const FVector3f& At, int32 Seed)
{
	const FVector3f Offset((At.X - 0.5f) / 0.42f, (At.Y - 0.5f) / 0.42f, (At.Z - 0.45f) / 0.24f);
	const float Erosion = Fractal(At * 4.f, Seed);
	const float Body = 1.f - Offset.Size() + 0.9f * (Erosion - 0.5f);
	const float Base = FMath::SmoothStep(0.25f, 0.33f, At.Z);
	return FMath::Clamp(Body * 2.5f, 0.f, 1.f) * Base;
}
} // namespace

TArray<float> Density(EShape Shape, int32 Resolution, int32 Frame, int32 Frames, int32 Seed, double Strength)
{
	TArray<float> Out;
	Out.SetNumZeroed(Resolution * Resolution * Resolution);
	const float Time = Frames > 1 ? static_cast<float>(Frame) / (Frames - 1) : 1.f;
	// Slices on all cores: the noise is a pure function of the voxel, so each slice is written by one worker.
	ParallelFor(Resolution, [&Out, Shape, Resolution, Time, Seed, Strength](int32 Z)
	{
		for (int32 Y = 0; Y < Resolution; ++Y)
		{
			for (int32 X = 0; X < Resolution; ++X)
			{
				const FVector3f At((X + 0.5f) / Resolution, (Y + 0.5f) / Resolution, (Z + 0.5f) / Resolution);
				const float Value = FMath::Clamp(static_cast<float>(Strength) * (Shape == EShape::Plume ? Plume(At, Time, Seed) : Cloud(At, Seed)), 0.f, 1.f);
				Out[(Z * Resolution + Y) * Resolution + X] = Value < 0.03f ? 0.f : Value;
			}
		}
	});
	return Out;
}
FCrop Crop(const TArray<float>& Voxels, int32 Resolution)
{
	FCrop Out;
	Out.Min = FIntVector(Resolution);
	Out.Max = FIntVector::ZeroValue;
	for (int32 Index = 0; Index < Voxels.Num(); ++Index)
	{
		if (Voxels[Index] > 0.f)
		{
			const FIntVector At(Index % Resolution, (Index / Resolution) % Resolution, Index / (Resolution * Resolution));
			Out.Min = Lower(Out.Min, At);
			Out.Max = Upper(Out.Max, At + FIntVector(1));
		}
	}
	Out.Max = Upper(Out.Max, Out.Min);
	const FIntVector Span = Out.Max - Out.Min;
	Out.Voxels.SetNumUninitialized(static_cast<int64>(Span.X) * Span.Y * Span.Z);
	for (int32 Z = 0; Z < Span.Z; ++Z)
	{
		for (int32 Y = 0; Y < Span.Y; ++Y)
		{
			for (int32 X = 0; X < Span.X; ++X)
			{
				const FIntVector At = Out.Min + FIntVector(X, Y, Z);
				Out.Voxels[(static_cast<int64>(Z) * Span.Y + Y) * Span.X + X] = FFloat16(Voxels[(At.Z * Resolution + At.Y) * Resolution + At.X]);
			}
		}
	}
	return Out;
}
} // namespace McpVolume
