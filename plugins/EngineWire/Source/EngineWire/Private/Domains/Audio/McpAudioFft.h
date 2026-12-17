// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// A complex fast Fourier transform for whole signals (impulse responses, rendered sounds): iterative radix-2
// Cooley-Tukey on double precision, any power-of-two size. Two real signals ride in one transform as its real and
// imaginary parts; a real, even (zero-phase) spectral weighting keeps them apart.
namespace McpAudioFft
{
/** The smallest power of two at least Count. */
int32 SizeFor(int32 Count);

/** In place; Re and Im hold a power-of-two count. The inverse divides by the size. */
void Transform(TArray<double>& Re, TArray<double>& Im, bool bInverse);

/** The frequency in Hz of bin K of a Size-point transform (negative frequencies folded to their magnitude). */
double BinHz(int32 K, int32 Size, double SampleRate);
} // namespace McpAudioFft
