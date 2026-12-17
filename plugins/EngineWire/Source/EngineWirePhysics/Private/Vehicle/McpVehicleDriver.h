// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "McpPhysicsDirector.h"
#include "Vehicle/McpVehicleRead.h"

#include "Dom/JsonObject.h"

class AActor;
class UClass;
class UWorld;

// The vehicle driver (McpVehicleDriver.cpp, McpVehicleDrive.cpp): an Actor Blueprint whose graph drives a placed Chaos
// car through its own movement component, as a player would, so the game shows the handling the model predicts:
//   BeginPlay: DriveBody and DriveMovement become the primitive at DriveCar's root and its wheeled movement (read here,
//     never held in the editor: a Blueprint car's construction script makes its components anew whenever it reruns);
//     the body starts at the held speed along its heading, and its inputs need no controller;
//   Tick: throttle and brake hold the forward speed, and the steering input steps through a schedule (none before
//     DriveStartSeconds, then each entry for DriveStepSeconds); the forward speed, the yaw rate (deg/s, right
//     positive), the lateral acceleration u r over the world's gravity (g) and the sideslip angle (deg) are written each tick, smoothed over
//     0.3 s, to variables a Play test reads.
// compile_vehicle with keepPlayTest places it and keeps a Play test: in each step's last part the measured lateral
// acceleration and yaw rate match the steady turn the model predicts for that input, at the Play test's own step. The
// schedule is written as the driver Blueprint's class defaults, so each car's driver has a Blueprint of its own
// (McpPhysicsDirector::PlanDirector): a driver whose Blueprint serves other actors too (as every driver placed before
// each car had its own shared /Game/Vehicles/BP_VehicleDriver) is replaced by one on a Blueprint of its own.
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
    /** Plan.Name: driverName, else the car's one driver, else <car>_Driver. Plan.Path: driverBlueprintPath, else the
     *  Blueprint that driver runs when it serves that driver alone, else one of its own, /Game/Vehicles/<level>/BP_<driver>
     *  (numbered past one serving another actor). Plan.Existing: the placed driver of that name, reused, or replaced
     *  (bReplace) when it runs another Blueprint or stands in another level than the car's. Plan.Level: the car's,
     *  where a new or replacing driver goes. */
    McpPhysicsDirector::FDirectorPlan Plan;
    /** Where a new driver goes: the one it replaces stood there, else at the car. */
    FTransform At;
};

/** False with Why and Code, writing nothing: PlanDirector's (ACTOR_NAME_TAKEN: an actor that is no driver, or one the
 *  caller may not see, answers to the name; BLUEPRINT_IN_USE: the Blueprint serves another actor; PATH_NOT_PERMITTED:
 *  the car's level is outside the caller's paths; NOT_AN_ACTOR_BLUEPRINT and the path codes for the Blueprint),
 *  DIRECTOR_IN_USE (the named driver drives another car), CAR_ALREADY_DRIVEN (another driver drives this car, named
 *  where the caller may see it), INVALID_ARGUMENT (the driver's name, <car>_Driver by default, past what a name holds). */
bool PlanDriver(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const AActor& Car, FDriverPlace& Out, FString& Why, FString& Code);

/** The schedule a driver runs at Speed (cm/s): playTestSteer, else along Car's handling curve up to most of its grip. */
FDrive DriveSchedule(const TSharedPtr<FJsonObject>& Payload, const FCar& Car, double Speed, double Gravity);

/** The driver of Place (McpPhysicsDirector::PlaceDirector: the placed one found again by name when it runs Class and
 *  is not replaced, else a new instance of Class in its place, in the car's level) pointed at Car, with the schedule
 *  on its variables; null when it could not be placed. Call it inside the compile's transaction, after the driver
 *  Blueprint compiled to Class. */
AActor* PlaceDriver(const FDriverPlace& Place, UClass* Class, AActor& Car, const FDrive& Drive);

/** The Play test's facts: in each step's last part the driver's measured lateral acceleration and yaw rate match the
 *  steady turn Written (the car as read back) makes for that input at the Play test's own step; the plan as drive. */
TArray<FString> DriveFacts(const TSharedPtr<FJsonObject>& Payload, const FCar& Written, const FDrive& Drive, const FString& Driver, const FString& BlueprintPath, FJsonObject& Report);
} // namespace McpVehicle
