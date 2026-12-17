// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Vehicle/McpVehicleRead.h"

class UClass;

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

// The tuned wheel classes (McpVehicleWheels.cpp).

/** A tuned value at the precision its class name carries, so a class reused by name holds exactly the value asked. */
double NamePrecision(double Value);

/** Where a tuned wheel's Blueprint goes: Folder/Name, a child of Parent (the class a tuned wheel was tuned from). */
struct FTunedWheelPlace
{
    UClass* Parent = nullptr;
    FString Name;
    FString PackagePath;
};
FTunedWheelPlace PlaceTunedWheel(UClass& Parent, const FString& Folder, const FWheel& W);

/** Whether the Blueprint can be there, writing nothing: inside the caller's paths, a wheel made from Parent already
 *  there (reused) or room for a new one; false with Why and Code (PATH_NOT_PERMITTED, ENGINE_CONTENT, INVALID_PATH,
 *  ASSET_ALREADY_EXISTS). */
bool CanHoldTunedWheel(const FTunedWheelPlace& Place, FString& Why, FString& Code);

/** The tuned wheel W's class at Place, its slip force (cornering stiffness, or graph) and friction on its defaults,
 *  saved: the one already there, else a new one. Null with Why and Code (the package's own refusal, PACKAGE_ERROR,
 *  CREATE_FAILED, SAVE_FAILED). */
UClass* TunedWheel(const FTunedWheelPlace& Place, const FWheel& W, bool& bOutMade, FString& Why, FString& Code);

/** Points wheel setup Index of Movement at Class. */
void SetWheelClass(UActorComponent& Movement, int32 Index, UClass* Class);
} // namespace McpVehicle
