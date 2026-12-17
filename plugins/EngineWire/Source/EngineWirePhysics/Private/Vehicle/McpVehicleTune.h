// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Vehicle/McpVehicleRead.h"

// compile_vehicle's tuning (McpVehicleTune.cpp) of a read Chaos car, by axle:
//   the understeer gradient at a speed, by Levenberg-Marquardt on dual numbers over the front and rear cornering
//   stiffness scales together with the steady turn's own sideslip velocity and yaw rate: the residuals are Chaos's own
//   steady-turn equations (v' = r' = 0, every wheel's force as Chaos makes it), the yaw gain the target gradient gives
//   (r / delta = 1 / (L / u + K u / g)), and the mean stiffness kept (so the tuning changes the balance, not the
//   overall response);
//   the grip limit and which axle reaches it first, from each axle's lateral capacity (the sum of its wheels' load x
//   surface x FrictionForceMultiplier, Chaos's own loads, the lateral load transfer cancelling within an axle) against
//   its share of the car's weight: the front kept (or set to limitG), the rear raised until it holds out a margin
//   longer, so at the limit the car runs wide rather than spins.
namespace McpVehicle
{
struct FTuneTargets
{
    double Speed = 2222.2;        // cm/s
    double UndersteerDegPerG = 1.0;
    double LimitG = 0.0;          // 0: keep the front axle's limit
    double RearMargin = 0.1;      // the rear axle's limit over the front's, less one
};

struct FTuning
{
    bool bOk = false;
    FString Why;
    double FrontStiffness = 1.0, RearStiffness = 1.0; // scales
    double FrontFriction = 1.0, RearFriction = 1.0;   // scales
    double FrontLimitG = 0.0, RearLimitG = 0.0;       // after
    int32 Iterations = 0;
};

FTuning TuneCar(const FCar& Car, const FTuneTargets& Targets);

/** The car with a tuning's scales on each wheel's cornering stiffness and friction. */
FCar Tuned(const FCar& Car, const FTuning& Tuning);

/** Each axle's grip limit in g: its lateral capacity over its share of the car's weight (statics or measured loads). */
void AxleLimits(const FVehicle& V, double& OutFrontG, double& OutRearG);
} // namespace McpVehicle
