// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Vehicle/McpVehicleRead.h"

#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// audit_vehicle's rules over a read Chaos car (McpVehicleAudit.cpp), shared by compile_vehicle's own proof:
//   stability     the linearised yaw and sideslip motion straight ahead is stable at every audited speed (an
//                 oversteering car is not, past its critical speed)
//   limit_balance at the grip limit of a steady turn the front axle clips first (the car pushes on at its limit); the
//                 rear clipping first loses the turn's yaw balance (note, or problem where the spin proof fails)
//   frame_rate    Chaos caps a wheel's slip force at the force that stops its sideways motion in one physics step,
//                 0.4 (m / wheels) |vy| / dt; below the speed C n dt / (0.4 m) that cap and not the cornering stiffness
//                 sets the handling, so it changes with the frame rate
//   spin          every steering input held from straight running at proveKmh keeps the sideslip angle inside
//                 sideSlipMaxDeg for all time (McpVehicleProof.h: proved, violated by a flown input, or unproved)
//   unmodelled    what the car does that the model leaves out: arcade torque controls it has on (longitudinal slip under
//                 drive and braking is never modelled, and not listed per car)
namespace McpVehicle
{
struct FAuditOptions
{
    TArray<double> SpeedsKmh = {40.0, 80.0, 120.0};
    double ProveKmh = 0.0;      // 0: no spin proof
    double SideSlipMaxDeg = 10.0;
    double ProofSeconds = 300.0;
    double SteerMax = 1.0;      // the proof covers held inputs up to this fraction of full lock
    bool bAsyncPhysics = false; // the physics step is fixed (Dt is the async step) rather than the frame
};

/** The report: verdict ok, problems (a rule fails) or unproved (no failure, but the spin proof found no
 *  certificate), problems[], notes[], car, speeds[] (linear handling and the steady-turn limit per speed) and spin. */
TSharedPtr<FJsonObject> AuditCar(const FCar& Car, const FAuditOptions& Options);

/** The steady turn's limit at Speed (cm/s): the largest lateral acceleration (g) over held inputs of either sign, and
 *  which axle's wheels clip first (0 front, 1 rear, -1 none before the largest input). */
struct FLimit
{
    double AyG = 0.0;
    double AtInput = 0.0;
    double SideSlipDeg = 0.0;
    int32 FirstAxle = -1;
    double FirstInput = 0.0;
};
FLimit LimitAt(const FCar& Car, double Speed);

/** Each wheel's steer per radian of the steered wheels' mean steer at Speed (cm/s), at a small held input. */
TArray<double> SteerPerRadian(const FCar& Car, double Speed);

/** The mean friction of the physical materials under Car's wheels, as Chaos's suspension traces find them. */
double GroundFriction(const AActor& Car, const FCar& Read);

/** The step Chaos's vehicle simulation takes: the async physics step, else one frame at Fps. */
double PhysicsStep(double Fps, bool& bOutAsync);

/** Each wheel's state as Chaos reports it in Play (GetWheelState on Car.Movement) into Rows; with bAtRest the springs'
 *  forces become the static loads, where every wheel is in contact (Car.bMeasuredLoads). False with Why where nothing
 *  was measured, reading nothing when Chaos holds fewer wheel states than the car has wheels (it never created the
 *  car's physics vehicle), since GetWheelState does not check its index. */
bool ReadWheelStates(FCar& Car, bool bAtRest, TArray<TSharedPtr<FJsonValue>>& Rows, FString& Why);

bool HandleCompileVehicle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAuditVehicle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpVehicle
