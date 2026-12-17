// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Audio/Music/McpBeatTrack.h"

// The beat tracker's steps (Ellis 2007, "Beat Tracking by Dynamic Programming", then a least-squares grid, its phase on
// the attacks, and the bar's first beat).
namespace McpBeatTrack
{
// Gaussian smoothing of a frame series (zero outside), Sigma in frames.
TArray<double> Smooth(const TArray<double>& In, double Sigma);

// Parabolic vertex of three neighbours, as an offset in [-0.5, 0.5].
double Vertex(double A, double B, double C);

/** The beat line A + k P (s) fitted to the beats, k counted in periods; Use marks the beats the refit kept. */
struct FGrid
{
    TArray<double> K, Y;
    TArray<bool> Use;
    double A = 0.0, P = 0.0;
};

/** The bar's first beat on the grid: Out's downbeat phase, contrast, first downbeat and downbeats. */
void Downbeats(const TArray<double>& Mel, const TArray<double>& Low, double FrameRate, const FGrid& Grid, const FOptions& Options, FBeats& Out);
} // namespace McpBeatTrack
