// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Vehicle/McpVehicle.h"

// The spin proof (McpVehicleProof.cpp): every steering input held from straight running at a speed keeps the sideslip
// angle inside a bound for all time. Per box of inputs (branch and bound, split while unproved):
//   1. the validated Taylor-model flow (McpTaylorFlow) of (v, r) from a small box of straight-running starts, the input
//      a constant state, each wheel's force on its Chaos branch (McpVehicleModel.cpp), every step's enclosure checked
//      against the bound;
//   2. once the motion has settled, a Lyapunov ellipse about the box's steady turns (P from the linearised turn at the
//      box's middle) that holds the flow's final set, lies inside the bound, and has every point of its boundary,
//      for every input of the box, moving inwards (Taylor-model branch and bound over the boundary angle and the
//      input): an invariant set, so the bound holds from then on.
// A held input whose flown motion (RK4 of the same model) passes the bound is a found spin.
namespace McpVehicle
{
/** The steering of each wheel for a held input in [-1, 1] at the proof's speed (Chaos's own steering law). */
using FSteerLaw = TFunctionRef<void(double Input, TArray<double>& OutDelta)>;

struct FSpinBox
{
    double Speed = 2000.0;       // cm/s
    double SideSlipMaxDeg = 10.0; // the bound: past it the car is spinning out
    double InputMax = 1.0;       // inputs over [-InputMax, InputMax]
    double Settle = 8.0;         // seconds of flow before the motion must have settled into an ellipse
    int32 MaxDepth = 7;          // halvings of an input box
    int32 MaxPatches = 20000;    // boundary patches an ellipse may take
    double MaxSeconds = 300.0;   // the proof's time budget: boxes left past it are unproved
    bool bAffine = true;         // each wheel's steer is affine in the input over a box of one sign (not Ackermann)
};

struct FSpinProof
{
    enum class EVerdict : uint8
    {
        Proved,   // every held input keeps the sideslip inside the bound for all time
        Violated, // a flown held input passed it (WorstInput)
        Unproved  // no flown input did, but some boxes were not proved
    };
    EVerdict Verdict = EVerdict::Unproved;
    int32 Boxes = 0;            // input boxes proved
    int32 Unproved = 0;         // boxes left unproved at the finest split
    double ProvedSideSlipDeg = 0.0; // the largest sideslip the proof allows
    double FlownSideSlipDeg = 0.0;  // the largest a flown input reached
    double WorstInput = 0.0;
    double SettledBy = 0.0;     // the latest time an ellipse took over
    FString Why;
};

FSpinProof ProveSpin(const FVehicle& Vehicle, const FSpinBox& Box, FSteerLaw SteerAt);

/** The flown motion of a held input from straight running: the largest sideslip (deg) over Seconds. */
double FlySideSlip(const FVehicle& Vehicle, double Speed, const TArray<double>& Delta, double Seconds);
} // namespace McpVehicle
