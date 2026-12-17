// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Vehicle/McpVehicleProof.h"

namespace McpPhysicsLatent
{
struct FDeadline;
}

// The spin proof's invariant ellipse (McpVehicleEllipse.cpp): about a box of held inputs' steady turns, with its boundary
// checked inward by Taylor-model branch and bound.
namespace McpVehicle::Spin
{
constexpr double SV = 100.0, SR = 0.1; // one unit of each scaled state: cm/s of v, rad/s of r

/** A box of held inputs: each wheel's steer over it as an affine model of the input (or its hull, not affine). */
struct FInputs
{
    double Lo = 0.0, Hi = 0.0;
    TArray<double> AtMid, Slope;   // per wheel: steer at the middle, and per unit of input
    TArray<double> AtLo, AtHi;     // per wheel, at the box's two ends
    TArray<double> HullLo, HullHi; // per wheel, at the two ends
};

FInputs InputsOf(FSteerLaw SteerAt, double Lo, double Hi);

/** Each wheel's steer as a model of the input model S. */
TArray<FTaylorModel> SteerModels(const FInputs& In, const FTaylorModel& S, bool bAffine);

/** The ellipse (z - zhat(s))^T P (z - zhat(s)) <= c in scaled states, zhat affine in the input. */
struct FEllipse
{
    double Mid = 0.0;
    double Hat[2] = {0.0, 0.0};   // the steady turn at the middle (scaled)
    double Grad[2] = {0.0, 0.0};  // its change per unit input (scaled)
    double P[2][2] = {};
    double M[2][2] = {};          // L^-T for P = L L^T: z - zhat = sqrt(c) M (cos t, sin t)
    double PinvVV = 0.0;
    double Rate = 0.0;            // |trace| of the linearised turn: at least its fastest mode's decay rate, 1/s
};

/** The ellipse about the box's steady turns; false where the turn at its middle is missing or not stable. */
bool EllipseAt(const FVehicle& V, double U, const FInputs& In, FEllipse& Out);

/** V of the states (v, r) as models, the input as a model. */
FTaylorModel Level(const FEllipse& E, const FTaylorModel& Lat, const FTaylorModel& Yaw, const FTaylorModel& S);

/** Whether the level set V = Root^2 moves inwards everywhere on it, for every input of the box (at most MaxPatches
 *  patches of boundary angle and input, and none once Deadline has passed). */
bool Inwards(const FVehicle& V, double U, const FInputs& In, const FEllipse& E, double Root, bool bAffine, int32 MaxPatches, const McpPhysicsLatent::FDeadline& Deadline);

/** Where the steady turn of the held steer Delta keeps a wheel at its grip edge: said, for an unproved box's why. */
FString EdgeOf(const FVehicle& V, double U, const TArray<double>& Delta);
} // namespace McpVehicle::Spin
