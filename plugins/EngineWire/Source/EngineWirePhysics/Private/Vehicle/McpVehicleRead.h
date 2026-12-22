// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Vehicle/McpVehicle.h"

#include "Curves/RichCurve.h"

class AActor;
class UActorComponent;

// A placed Chaos wheeled vehicle read into the handling model (McpVehicleRead.cpp), by reflection on its
// ChaosWheeledVehicleMovementComponent and wheel classes (the ChaosVehicles plugin is not linked) and with Chaos's own
// vehicle code (ChaosVehiclesCore, an engine module) for what that code decides: the steering law, the sprung masses and
// the downforce.
namespace McpVehicle
{
struct FSteering
{
    uint8 Type = 1;          // Chaos::ESteerType: 0 single angle, 1 angle ratio, 2 Ackermann
    double AngleRatio = 0.7;
    double TrackWidth = 0.0, WheelBase = 0.0; // cm, Chaos's wheel layout (twice the largest offsets)
    TArray<FVector2D> SpeedCurve;              // mph -> steering scale, as Chaos samples the SteeringCurve
    // the input's shaping before it reaches the physics thread, FVehicleInputRateConfig::CalcControlFunction on
    // SteeringInputRate: EInputFunctionType 0 linear, 1 squared (the movement component's default), 2 the user curve
    uint8 InputFunction = 1;
    FRichCurve InputCurve;
};

struct FCar
{
    FVehicle Model;                // at rest: no downforce (ModelAt adds it at a speed)
    FSteering Steering;
    TArray<double> MaxSteerDeg;    // per wheel
    TArray<double> Side;           // per wheel: its resting y (Chaos's WheelSide)
    TArray<double> StaticShare;    // per wheel: the share of a load at the centre of mass its spring carries
    TArray<FString> WheelClasses;  // per wheel: the wheel class path
    TArray<FVector> Rest;          // per wheel: its resting position in the root body's frame, cm
    TArray<FString> Unmodelled;    // what this car does that the model leaves out
    double LiftConstant = 0.0;     // downforce per (m/s)^2 of forward speed, kg cm/s^2 (0.5 A Cl rho, cm units)
    double ComHeight = 0.0;        // cm above the contact plane at rest
    bool bMeasuredLoads = false;   // static spring forces read from the running game rather than from statics
    UActorComponent* Movement = nullptr;
};

/** A wheel's slip force and friction as Wheel (a wheel class's defaults) holds them into W: its CorneringStiffness (x
 *  10000, as Chaos holds it), FrictionForceMultiplier and LateralSlipGraph as Chaos samples it (empty: none). */
void ReadSlip(const UObject& Wheel, FWheel& W);

/** Reads Car. PhysicsDt is the vehicle simulation's step; SurfaceFriction the ground's physical material friction.
 *  False with Why and Code where the actor is not a Chaos wheeled vehicle the model can stand for. */
bool ReadCar(AActor& Car, double PhysicsDt, double SurfaceFriction, FCar& Out, FString& Why, FString& Code);

/** The model at forward speed Speed (cm/s): the downforce there carried by the springs as a load at the centre of mass. */
FVehicle ModelAt(const FCar& Car, double Speed);

/** The steering of the movement component Movement, its wheels at rest at Rest (cm, root body frame). */
void ReadSteering(const UActorComponent& Movement, const TArray<FVector>& Rest, FSteering& Out);

/** The steering input Chaos's physics thread receives for a held SetSteeringInput value Input in [-1, 1]. */
double ShapedInput(const FSteering& Steering, double Input);

/** True where that shaping never falls as the input rises (a box's steer then lies between its ends' steers). */
bool MonotoneInput(const FSteering& Steering);

/** Each wheel's steer (radians, right positive) for a held input in [-1, 1] at Speed (cm/s), by Chaos's own law
 *  (the input shaped as the movement component shapes it). */
void SteerAt(const FCar& Car, double Speed, double Input, TArray<double>& OutDelta);

/** The same for an input already shaped (what the physics thread receives). */
void SteerAtShaped(const FCar& Car, double Speed, double Shaped, TArray<double>& OutDelta);
} // namespace McpVehicle
