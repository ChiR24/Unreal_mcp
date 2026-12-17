// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Flight/McpFlight.h"

class FJsonValue;

namespace McpPhysicsLatent
{
struct FDeadline;
}

// The flight proofs and flying-quality rules (McpFlightProof.cpp, McpFlightTune.cpp, McpFlightQualities.cpp).
namespace McpFlight
{
/** The gusts the proof covers: every sharp-edged vertical gust (earth axes) with |gust| <= GustCms, struck at trim. */
struct FGustBox
{
    double GustCms = 500.0;
    double Seconds = 10.0;  // the flown worst gusts' span (the proof itself holds for all time)
    int32 MaxDepth = 24;    // halvings a surface patch may take
    int32 MaxPatches = 100000;
    double Margin = 0.01;   // the decay rate of V (1/s) the ellipsoid's shape must keep; half, 2 and 4 times it are tried too
    const McpPhysicsLatent::FDeadline* Deadline = nullptr; // the wall-clock budget: past it the proof stops, unproved
};

struct FGustProof
{
    enum class EVerdict : uint8
    {
        Proved,   // an invariant ellipsoid holds the motion for all time, its angle of attack below the stall's
        Violated, // a flown steady gust took the angle of attack past the stall (SampledAt)
        Unproved  // no flown gust did, but no certificate was found
    };
    EVerdict Verdict = EVerdict::Unproved;
    double Level = 0.0;          // c of the invariant ellipsoid V <= c
    double Margin = 0.0;         // the decay rate its shape was held to
    double AlphaHiDeg = 0.0;     // the proved bounds on the angle of attack, gust included
    double AlphaLoDeg = 0.0;
    double SpeedBandCms = 0.0;   // the proved bound on |u - u_trim|
    int32 Patches = 0;           // surface patches the proof took
    double Seconds = 0.0;        // the wall-clock time it took
    bool bOutOfTime = false;     // unproved because the budget ran out
    double SampledTan = -HUGE_VAL; // the highest |tan(alpha)| a flown worst gust reached
    double SampledAt = 0.0;
    FString Why;
};
FGustProof ProveGust(const FAircraft& Aircraft, const FTrim& Trim, const FGustBox& Box);

/** MIL-F-8785C Level 1 limits for a flight phase category: A (combat, precise tracking), B (cruise, climb), C
 *  (take-off, approach, landing). */
struct FLimits
{
    double ShortPeriodMin = 0.35, ShortPeriodMax = 1.30;
    double PhugoidMin = 0.04;
    double DutchRollMin = 0.19, DutchRollZetaOmega = 0.35, DutchRollOmega = 1.0;
    double RollTauMax = 1.0;
    double SpiralDoubleMin = 12.0; // seconds to double, for a divergent spiral
    double RollSpiralZetaOmega = 0.0; // a coupled roll-spiral oscillation's least damping x frequency; 0: not permitted
};
FLimits LimitsFor(TCHAR Category);

/** Each mode against the limits: rows for the report and problems found. */
struct FQualities
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    TArray<FString> Failed;
};
FQualities Judge(const FModes& Modes, const FLimits& Limits);

/** The longest frame step at which the director's forces, applied once a frame, keep every decaying mode decaying, and
 *  the mode that sets it (HUGE_VAL and no mode when none decays). */
struct FFrameBound
{
    double Seconds = HUGE_VAL;
    FString Mode;
};
FFrameBound FrameBound(const FModes& Modes);

/** Levenberg-Marquardt on the tuned derivatives (each within its bounds) so every mode meets the limits with margin,
 *  staying near where it started; the mode gradients come from ModesAt. */
struct FTuning
{
    bool bMet = false;
    int32 Iterations = 0;
    TArray<FString> Changed; // "Cmq -14.3 -> -18.2"
};
FTuning TuneModes(FAircraft& InOutAircraft, double Speed, const FLimits& Limits, const TArray<int32>& Which);
} // namespace McpFlight
