// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// Octave bands for room acoustics (ISO 3382-1 reports 125 Hz to 4 kHz), the surfaces a room is made of with their
// absorption and scattering per band, the air's own absorption by ISO 9613-1, and octave-band filters (Butterworth
// band-passes of order 3, as IEC 61260 class filters are built) for reading a decay per band out of sampled sound.
namespace McpAcoustic
{
constexpr int32 Bands = 6;
constexpr double BandHz[Bands] = {125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0};
constexpr int32 MidBand = 3;                  // 1 kHz; the mid-frequency values ISO 3382 averages are 500 Hz and 1 kHz
constexpr double SpeedOfSound = 34300.0;      // cm a second at 20 C

struct FBands
{
    double V[Bands] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    static FBands All(double Value)
    {
        FBands Out;
        for (double& Item : Out.V)
        {
            Item = Value;
        }
        return Out;
    }
    double& operator[](int32 Band) { return V[Band]; }
    double operator[](int32 Band) const { return V[Band]; }
    double Max() const { return FMath::Max(FMath::Max3(V[0], V[1], V[2]), FMath::Max3(V[3], V[4], V[5])); }
    double Mid() const { return 0.5 * (V[2] + V[3]); } // 500 Hz and 1 kHz
};

/** A surface a room is made of: absorption per band (0-1), one scattering coefficient (0-1), and mass per area. */
struct FSurface
{
    FString Name;
    FBands Absorption;
    double Scattering = 0.1;
    double DensityKgM3 = 1200.0; // a wall's mass per area is this times its thickness (the mass law of transmission)
};

/** The built-in surfaces, by name (concrete, brick, plaster, gypsum, wood, glass, carpet, curtain, tile, grass,
 *  water, metal, acoustic, earth, rock, snow, foliage, seating). */
const TArray<FSurface>& Surfaces();
const FSurface* FindSurface(const FString& Name);

/** The built-in surface a material or physical material name reads as (by the words in it), plaster when none fits. */
const FSurface& SurfaceForName(const FString& MaterialName);

/** The air's absorption in dB per metre by ISO 9613-1 (temperature C, relative humidity %, pressure kPa). */
double AirAttenuationDbPerM(double Hz, double TemperatureC = 20.0, double HumidityPct = 50.0, double PressureKPa = 101.325);

/** Energy kept per centimetre of air, per band: 10^(-dB/m / 1000) per cm. */
FBands AirEnergyPerCm(double TemperatureC = 20.0, double HumidityPct = 50.0);

/** An octave band-pass at Centre Hz for SampleRate (third-order Butterworth, edges at Centre / sqrt 2 and Centre * sqrt 2,
 *  three biquad sections), run over Samples in place. */
void OctaveFilter(TArray<float>& Samples, double Centre, double SampleRate);
} // namespace McpAcoustic
