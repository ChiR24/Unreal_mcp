// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Vehicle/McpVehicleRead.h"

#include "Dom/JsonObject.h"

class AActor;
class UClass;
class UWorld;

// The vehicle driver (McpVehicleDriver.cpp, McpVehicleDrive.cpp): an Actor Blueprint whose graph drives a placed Chaos
// car through its own movement component, as a player would, so the game shows the handling the model predicts:
//   BeginPlay: the car's body starts at the held speed along its heading, and its inputs need no controller;
//   Tick: throttle and brake hold the forward speed, and the steering input steps through a schedule (none before
//     DriveStartSeconds, then each entry for DriveStepSeconds); the forward speed, the yaw rate (deg/s, right
//     positive), the lateral acceleration u r over the world's gravity (g) and the sideslip angle (deg) are written each tick, smoothed over
//     0.3 s, to variables a Play test reads.
// compile_vehicle with keepPlayTest places it and keeps a Play test: in each step's last part the measured lateral
// acceleration and yaw rate match the steady turn the model predicts for that input, at the Play test's own step. The
// schedule is written as the driver Blueprint's class defaults, so each car's driver has a Blueprint of its own.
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

/** Which driver and Blueprint compile_vehicle's keepPlayTest writes, settled before anything is written. */
struct FDriverPlace
{
    FString Name;             // driverName, else the car's one driver, else <car>_Driver
    FString Path;             // driverBlueprintPath, else the Blueprint that driver runs, else one of its own
    AActor* Driver = nullptr; // the placed driver of that name, when there is one (before the Blueprint is compiled)
};

/** False with Why and Code, writing nothing: NOT_AN_ACTOR_BLUEPRINT or a path code for the Blueprint, ACTOR_NAME_TAKEN
 *  (another actor answers to the name), DIRECTOR_IN_USE (the named driver drives another car), CAR_ALREADY_DRIVEN
 *  (another driver drives this car), BLUEPRINT_IN_USE (the Blueprint serves another actor). */
bool PlanDriver(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const AActor& Car, FDriverPlace& Out, FString& Why, FString& Code);

/** The schedule a driver runs at Speed (cm/s): playTestSteer, else along Car's handling curve up to most of its grip. */
FDrive DriveSchedule(const TSharedPtr<FJsonObject>& Payload, const FCar& Car, double Speed, double Gravity);

/** The driver of Place (placed when there is none, as an instance of Class) pointed at Car and its Movement, with the
 *  schedule on its variables; null when it could not be placed. */
AActor* PlaceDriver(const FDriverPlace& Place, UClass* Class, AActor& Car, UObject* Movement, const FDrive& Drive);

/** The Play test's facts: in each step's last part the driver's measured lateral acceleration and yaw rate match the
 *  steady turn Written (the car as read back) makes for that input at the Play test's own step; the plan as drive. */
TArray<FString> DriveFacts(const TSharedPtr<FJsonObject>& Payload, const FCar& Written, const FDrive& Drive, const FString& Driver, const FString& BlueprintPath, FJsonObject& Report);
} // namespace McpVehicle
