// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Biome/McpBiome.h"

// The ground grid as the landmarks' rules and walk read it (McpBiomeLandmarkModel.cpp, McpBiomeLandmarkWalk.cpp).
namespace McpBiome
{
namespace LandmarkGrid
{
inline FVector2D SampleAt(const FGround& Ground, int32 Index)
{
    return Ground.Origin + FVector2D(Index % Ground.Width, Index / Ground.Width) * Ground.Cell;
}

inline int32 IndexOf(const FGround& Ground, const FVector2D& At)
{
    const FVector2D Local = (At - Ground.Origin) / Ground.Cell;
    const int32 X = FMath::RoundToInt(Local.X), Y = FMath::RoundToInt(Local.Y);
    return X < 0 || Y < 0 || X >= Ground.Width || Y >= Ground.Height ? INDEX_NONE : Y * Ground.Width + X;
}

// Each ground sample within Radius of At (a cell's diagonal more, so a footprint between samples is covered).
// Clipped, the samples off the grid are left out; else a footprint reaching off the grid fails.
template <typename FEach> inline bool ForFootprint(const FGround& Ground, const FVector2D& At, double Radius, FEach&& Each, bool bClip = false)
{
    const double Reach = Radius + 0.71 * Ground.Cell;
    const FVector2D Lo = (At - FVector2D(Reach) - Ground.Origin) / Ground.Cell, Hi = (At + FVector2D(Reach) - Ground.Origin) / Ground.Cell;
    if (!bClip && (FMath::FloorToInt(Lo.X) < 0 || FMath::FloorToInt(Lo.Y) < 0 || FMath::CeilToInt(Hi.X) >= Ground.Width || FMath::CeilToInt(Hi.Y) >= Ground.Height))
    {
        return false;  // it would stand off the ground read
    }
    for (int32 Y = FMath::Max(0, FMath::CeilToInt(Lo.Y)); Y <= FMath::Min(Ground.Height - 1, FMath::FloorToInt(Hi.Y)); ++Y)
    {
        for (int32 X = FMath::Max(0, FMath::CeilToInt(Lo.X)); X <= FMath::Min(Ground.Width - 1, FMath::FloorToInt(Hi.X)); ++X)
        {
            const int32 Index = Y * Ground.Width + X;
            if (FVector2D::Distance(SampleAt(Ground, Index), At) <= Reach && !Each(Index))
            {
                return false;
            }
        }
    }
    return true;
}
} // namespace LandmarkGrid
} // namespace McpBiome
