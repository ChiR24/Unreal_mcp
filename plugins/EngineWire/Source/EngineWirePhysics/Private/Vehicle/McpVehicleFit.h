// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Vehicle/McpVehicleRead.h"

#include "Dom/JsonObject.h"

class UObject;

// compile_vehicle's tyres (McpVehicleFit.cpp): a Magic Formula per axle, given (B, C, D, E) or fitted to measured
// (slip angle, Fy / Fz) samples by Levenberg-Marquardt on dual numbers, put on each wheel as the LateralSlipGraph Chaos
// will run (the formula at the wheel's own resting load, at Chaos's sample points to graphMaxDeg) with the formula's
// peak D as its FrictionForceMultiplier, so the grip clips where the formula peaks at rest.
namespace McpVehicle
{
/** The tyres the request names (tyre for both axles, frontTyre and rearTyre for one) on Car's wheels; OutReport per axle
 *  holds the formula and the fit. True with nothing changed when none is named; false with Why on a bad spec. */
bool ApplyTyres(const TSharedPtr<FJsonObject>& Payload, FCar& Car, TSharedPtr<FJsonObject>& OutReport, FString& Why);

/** Tyre on W: its graph as the formula at the load Chaos gives the wheel at rest, at Chaos's sample points to MaxDeg,
 *  and its peak D as the friction, the grip there. */
void PutTyre(FWheel& W, const FPacejka& Tyre, double MaxDeg);

/** Graph written as the LateralSlipGraph of a wheel's defaults: a key at each sample point (force / 10000, linear). */
void WriteGraph(UObject& Defaults, const FGraph& Graph);

/** Whether a wheel's defaults hold Graph as WriteGraph writes it (the same keys, no external curve). */
bool HoldsGraph(const UObject& Defaults, const FGraph& Graph);

/** Graph as the keys a wheel's defaults hold when it differs from them by no more than rounding (1e-5 of its range and
 *  its peak): a graph read off the wheel and tuned to what it already does is then that graph, not a new one a bit off. */
void KeepSameGraph(const UObject& Defaults, FGraph& Graph);

/** A short tag naming Graph's keys (a tuned wheel class is named by it). */
FString GraphTag(const FGraph& Graph);
} // namespace McpVehicle
