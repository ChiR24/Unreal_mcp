// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Vehicle/McpVehicleRead.h"

#include "Dom/JsonObject.h"

class AActor;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// The vehicle driver (McpVehicleDriver.cpp, McpVehicleDrive.cpp): an Actor Blueprint whose graph drives a placed Chaos
// car through its own movement component, as a player would, so the game shows the handling the model predicts:
//   BeginPlay: the car's body starts at the held speed along its heading, and its inputs need no controller;
//   Tick: throttle and brake hold the forward speed, and the steering input steps through a schedule (none before
//     DriveStartSeconds, then each entry for DriveStepSeconds); the forward speed, the yaw rate (deg/s, right
//     positive), the lateral acceleration u r over the world's gravity (g) and the sideslip angle (deg) are written each tick, smoothed over
//     0.3 s, to variables a Play test reads.
// compile_vehicle with keepPlayTest places it and keeps a Play test: in each step's last part the measured lateral
// acceleration and yaw rate match the steady turn the model predicts for that input, at the Play test's own step.
namespace McpVehicle
{
inline const TCHAR* const DriverTag = TEXT("EngineWire vehicle driver");

namespace DriverVars
{
inline const TCHAR* const Car = TEXT("DriveCar");
inline const TCHAR* const Body = TEXT("DriveBody");
inline const TCHAR* const Movement = TEXT("DriveMovement");
inline const TCHAR* const Speed = TEXT("DriveSpeed");
inline const TCHAR* const Steer = TEXT("DriveSteer");
inline const TCHAR* const StartSeconds = TEXT("DriveStartSeconds");
inline const TCHAR* const StepSeconds = TEXT("DriveStepSeconds");
inline const TCHAR* const Gravity = TEXT("DriveGravity");
inline const TCHAR* const ForwardSpeed = TEXT("DriveForwardSpeed");
inline const TCHAR* const YawRate = TEXT("DriveYawRate");
inline const TCHAR* const LateralG = TEXT("DriveLateralG");
inline const TCHAR* const SideSlip = TEXT("DriveSideSlipDeg");
} // namespace DriverVars

/** The schedule a driver runs: the held speed (cm/s), the steering inputs and their timing (game seconds). */
struct FDrive
{
    double Speed = 2222.2;
    TArray<double> Steer;
    double StartSeconds = 2.0;
    double StepSeconds = 4.0;
    double SettleSeconds = 2.0; // the part of each step before it is judged
    double Gravity = 980.0;     // the world's, cm/s^2
};

/** The driver's recipe for McpBlueprintBehaviour::Author. */
TSharedPtr<FJsonObject> DriverRecipe(const FDrive& Drive);

/** compile_vehicle's keepPlayTest: the driver written and placed for Car (Written, as read back), its schedule chosen
 *  from the steady-turn limit, and the Play test kept into Report (playTest, drive). False with Why, Code on a fault. */
bool KeepDriveTest(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload,
                   AActor& Car, const FCar& Written, double Speed, FJsonObject& Report, FString& Why, FString& Code);
} // namespace McpVehicle
