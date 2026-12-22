// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/Solvers/Validated/McpDual.h"
#include "Foundation/Solvers/Validated/McpTaylorModel.h"
#include "Vehicle/McpVehicleTyre.h"

// A Chaos wheeled vehicle's handling (animation_physics compile_vehicle, audit_vehicle): the planar motion at a held
// forward speed u, lateral velocity v and yaw rate r (vehicle axes: x forward, y right, z up, r > 0 turning right), with
// each wheel's lateral force exactly as Chaos's FSimpleWheelSim makes it (ChaosVehiclesCore WheelSystem.cpp):
//   the slip angle |atan(vy / vx)| of the wheel's ground velocity in its steered frame, times the cornering stiffness,
//   or where the wheel has a LateralSlipGraph that graph at the slip angle (McpVehicleTyre.h);
//   no more than the force that stops the sideways motion in one physics step, 0.4 (m / wheels) |vy| / dt;
//   inside the friction circle load x surface friction x FrictionForceMultiplier, and past it that grip times
//   SideSlipModifier; opposing vy. The load is Chaos's: WheelLoadRatio of the spring force (the static load plus the
//   lateral transfer) and the rest its resting force.
namespace McpVehicle
{
using McpValidated::FDual;
using McpValidated::FTaylorModel;

struct FWheel
{
    FName Bone;
    double X = 0.0, Y = 0.0;    // contact from the centre of mass, cm
    double Stiffness = 0.0;     // kg cm/s^2 per radian: the wheel's CorneringStiffness x 10000, as Chaos holds it
    double Friction = 1.0;      // FrictionForceMultiplier
    double SideSlip = 1.0;      // SideSlipModifier
    double Resting = 0.0;       // Chaos's resting force (its sprung mass x g), kg cm/s^2
    double Static = 0.0;        // the load the springs carry at rest, from the centre of mass
    double LoadRatio = 0.5;     // WheelLoadRatio
    double Transfer = 0.0;      // load gained per unit lateral acceleration, (kg cm/s^2) per (cm/s^2), signed
    double MaxSteer = 0.0;      // radians at full input
    bool bSteers = false;
    int32 Axle = 0;             // 0 front, 1 rear (by the wheel's x)
    FGraph Graph;               // the LateralSlipGraph as Chaos samples it; empty: the force is slip x Stiffness
    bool bTyre = false;         // the graph is Tyre's Magic Formula at the load TyreLoad (compile_vehicle's fit)
    FPacejka Tyre;
    double TyreLoad = 0.0;
    double TyreMaxDeg = 0.0;    // the slip range Tyre's graph was asked to, before a tuning stretched it
    FGraph Read;                // a graph read off the wheel as it was before a tuning reshaped it into Graph (empty: Graph)
    double ReadStretch = 1.0;   // that reshape: Graph's force at slip angle a is ReadForce x Read's at ReadStretch a
    double ReadForce = 1.0;
};

/** The force Chaos's slip makes at slip angle Slip (radians, >= 0): the graph's, else slip x the cornering stiffness. */
template <typename T>
T SlipForce(const FWheel& W, const T& Slip)
{
    return W.Graph.IsEmpty() ? Slip * W.Stiffness : GraphAt(W.Graph.X, W.Graph.Y, Slip * (180.0 / UE_DOUBLE_PI));
}

/** A graph wheel's force at the sample points X (degrees) with a tuning's Scale (double or dual) on its slope at no
 *  slip, the graph Chaos samples there: a Magic Formula's at its stiffness factor B times Scale; a read graph's (Read)
 *  at its reshape with the slip axis stretched by Scale more, so the slope at no slip moves with Scale and the peak's
 *  force does not (it moves along the slip axis, where X must still reach it). */
template <typename T>
TArray<T> GraphValues(const FWheel& W, const TArray<double>& X, const T& Scale)
{
    if (W.bTyre)
    {
        return TyreGraph(W.Tyre, W.TyreLoad, X, Scale);
    }
    const FGraph& Source = W.Read.IsEmpty() ? W.Graph : W.Read;
    TArray<T> Y;
    for (const double Deg : X)
    {
        Y.Add(GraphAt(Source.X, Source.Y, Scale * (W.ReadStretch * Deg)) * W.ReadForce);
    }
    return Y;
}

/** The same with a tuning's Scale (double or dual) on the slope at no slip: on the cornering stiffness, or on the graph
 *  (GraphValues) at the wheel's own sample points, exactly the graph a tuning with that scale writes. */
template <typename T>
T SlipForce(const FWheel& W, const T& Slip, const T& Scale)
{
    if (W.Graph.IsEmpty())
    {
        return Slip * W.Stiffness * Scale;
    }
    return GraphAt(W.Graph.X, GraphValues(W, W.Graph.X, Scale), Slip * (180.0 / UE_DOUBLE_PI));
}

/** The slip force's slope at no slip, per radian (the cornering stiffness, or the graph's first segment). */
double InitialStiffness(const FWheel& W);

struct FVehicle
{
    double Mass = 1000.0;  // kg
    double Iz = 1.0;       // yaw inertia about the centre of mass, kg cm^2
    double Height = 50.0;  // centre of mass above the ground, cm
    double Gravity = 980.0;
    double Surface = 1.0;  // the ground's physical material friction
    double Dt = 1.0 / 60.0; // the physics step
    TArray<FWheel> Wheels;
    double Wheelbase() const;
};

/** The lateral force on one wheel, along its steered y axis, as Chaos computes it (double or dual); with Scale a
 *  tuning's scale on its slip force (SlipForce), else the wheel's own. */
template <typename T>
T LateralForce(const FVehicle& V, const FWheel& W, const T& Vx, const T& Vy, const T& Load, const T* Scale = nullptr)
{
    using McpValidated::ValueOf;
    if (ValueOf(Load) <= 0.0 || ValueOf(Vx) <= 0.0 || McpValidated::Abs(ValueOf(Vy)) <= 0.05)
    {
        return Vx * 0.0;
    }
    const T Slip = McpValidated::Atan(McpValidated::Abs(Vy) / Vx);
    T Force = McpValidated::Min(Scale ? SlipForce(W, Slip, *Scale) : SlipForce(W, Slip), McpValidated::Abs(Vy) * (0.4 * V.Mass / V.Wheels.Num() / V.Dt));
    const T Grip = Load * (V.Surface * W.Friction);
    if (ValueOf(Force) > ValueOf(Grip))
    {
        Force = Grip * W.SideSlip;
    }
    return ValueOf(Vy) > 0.0 ? -Force : Force;
}

/** v' and r' at forward speed U with each wheel steered by Delta[i] (radians, right positive); with StiffnessScale,
 *  each wheel's slip force scaled by its entry (a tuning's unknowns, SlipForce). */
template <typename T>
void Rates(const FVehicle& V, double U, const T& Lat, const T& Yaw, const TArray<T>& Delta, T& OutLat, T& OutYaw, const TArray<T>* StiffnessScale = nullptr)
{
    const T Ay = Yaw * U; // the lateral acceleration of the steady turn the load transfer follows
    T Fy = Lat * 0.0, Mz = Lat * 0.0;
    for (int32 I = 0; I < V.Wheels.Num(); ++I)
    {
        const FWheel& W = V.Wheels[I];
        const T Gx = U - Yaw * W.Y, Gy = Lat + Yaw * W.X;
        const T C = McpValidated::Cos(Delta[I]), S = McpValidated::Sin(Delta[I]);
        const T Vx = Gx * C + Gy * S, Vy = Gy * C - Gx * S;
        const T Load = W.Resting + (W.Static + Ay * W.Transfer - W.Resting) * W.LoadRatio;
        const T F = LateralForce(V, W, Vx, Vy, Load, StiffnessScale ? &(*StiffnessScale)[I] : nullptr);
        const T Bx = -(F * S), By = F * C;
        Fy += By;
        Mz += By * W.X - Bx * W.Y;
    }
    OutLat = Fy / V.Mass - Yaw * U;
    OutYaw = Mz / V.Iz;
}

/** The same over Taylor models: each wheel's force on the branch its bounds decide, and where they do not, a model
 *  that holds on either branch. */
void RatesModel(const FVehicle& V, double U, const FTaylorModel& Lat, const FTaylorModel& Yaw, const TArray<FTaylorModel>& Delta,
                FTaylorModel& OutLat, FTaylorModel& OutYaw);

/** A steady turn at speed U and the steering Delta: v and r with v' = r' = 0. */
struct FSteady
{
    bool bFound = false;
    double Lat = 0.0, Yaw = 0.0;
    double AyG = 0.0;        // lateral acceleration in g
    double SideSlipDeg = 0.0;
    TArray<bool> Clipped;    // each wheel past its grip
    TArray<double> GripUse;  // each wheel's demanded force over its grip (past 1: clipped)
};
FSteady SteadyTurn(const FVehicle& V, double U, const TArray<double>& Delta, const FSteady* Guess = nullptr);

/** The yaw and sideslip mode at speed U straight ahead, and the linear handling numbers. */
struct FHandling
{
    bool bStable = false;
    double Re[2] = {0.0, 0.0}, Im[2] = {0.0, 0.0};
    double Damping = 1.0, FrequencyHz = 0.0;
    double UndersteerDegPerG = 0.0;   // K: steer angle beyond Ackermann per g of lateral acceleration
    double CharacteristicKmh = 0.0;   // understeer: the speed of greatest yaw gain; oversteer: the critical speed
    double YawGain = 0.0;             // steady r per radian of mean steer
};
FHandling HandlingAt(const FVehicle& V, double U, const TArray<double>& SteerPerRadian);
} // namespace McpVehicle
