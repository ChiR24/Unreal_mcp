// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Vehicle/McpVehicleRead.h"

#include "Dom/JsonObject.h"

class UBlueprint;
class UClass;

// compile_vehicle's tuning (McpVehicleTune.cpp) of a read Chaos car, by axle:
//   the understeer gradient at a speed, by Levenberg-Marquardt on dual numbers over the front and rear cornering
//   stiffness scales together with the steady turn's own sideslip velocity and yaw rate: the residuals are Chaos's own
//   steady-turn equations (v' = r' = 0, every wheel's force as Chaos makes it), the yaw gain the target gradient gives
//   (r / delta = 1 / (L / u + K u / g)), and the mean stiffness kept (so the tuning changes the balance, not the
//   overall response);
//   the grip limit and which axle reaches it first, from each axle's lateral capacity (the sum of its wheels' load x
//   surface x FrictionForceMultiplier, or a graph's highest sample where that is lower; Chaos's own loads, the lateral
//   load transfer cancelling within an axle) against its share of the car's weight: the front kept (or set to limitG),
//   the rear raised until it holds out a margin longer, so at the limit the car runs wide rather than spins.
// A graph wheel's friction scale moves its peak force and its stiffness scale its slope at no slip, which moves the peak
// along the slip axis (by the friction over the stiffness): its graph is written over a slip range stretched as far, so
// the peak stays in what Chaos samples. Each axle's limit is then read from the graphs as written (Chaos samples a
// reshaped graph at other points than its peak) and the friction pass run again until both are what was asked.
namespace McpVehicle
{
struct FTuneTargets
{
    double Speed = 2222.2;        // cm/s
    double UndersteerDegPerG = 1.0;
    double LimitG = 0.0;          // 0: keep the front axle's limit
    double FrontG = 0.0, RearG = 0.0; // the limits kept when LimitG is 0, the rear's at least (0: those of the car tuned)
    double RearMargin = 0.1;      // the rear axle's limit over the front's, less one
};

struct FTuning
{
    bool bOk = false;
    FString Why;
    double FrontStiffness = 1.0, RearStiffness = 1.0; // scales
    double FrontFriction = 1.0, RearFriction = 1.0;   // scales
    double FrontSpan = 1.0, RearSpan = 1.0;           // a graph's slip range, times the range it had
    double FrontAskG = 0.0, RearAskG = 0.0;           // the limits it brings the axles to
    double FrontLimitG = 0.0, RearLimitG = 0.0;       // after
    int32 Iterations = 0;                             // Levenberg-Marquardt's, over every friction pass
    int32 Passes = 0;                                 // the friction passes
};

FTuning TuneCar(const FCar& Car, const FTuneTargets& Targets);

/** The car with a tuning's scales on each wheel's cornering stiffness (or graph) and friction, a graph sampled over
 *  its slip range times the axle's span (GraphSpanDeg) where that is above one. */
FCar Tuned(const FCar& Car, const FTuning& Tuning);

/** Each axle's grip limit in g: its lateral capacity over its share of the car's weight (statics or measured loads). */
void AxleLimits(const FVehicle& V, double& OutFrontG, double& OutRearG);

// The tuned wheel classes (McpVehicleWheels.cpp).

/** What a tuned wheel's class cannot give back, kept with its Blueprint (McpVehicleTuned.cpp): the grip limit its axle
 *  was tuned to, before its name rounded the friction for it, and the Magic Formula its graph was made from, before the
 *  tuning moved it, asked to TyreMaxDeg. */
struct FTunedRecord
{
    double LimitG = 0.0;
    bool bTyre = false;
    FPacejka Tyre;
    double TyreMaxDeg = 0.0;
};
void KeepTunedRecord(UBlueprint& Wheel, const FTunedRecord& Record);

/** Car with each tuned wheel's slip force and friction read from the class it was tuned from (PlaceTunedWheel's parent)
 *  and the tyre an earlier compile gave it put on again, so a compile tunes the car's own wheels and tyres whichever
 *  tuning it runs now: compiled again to the same target, it lands on the same wheels, where tuning the tuned ones
 *  would move them by what their names rounded off. */
FCar TunedFrom(const FCar& Car);

/** Into Targets the grip a tuning keeps when limitG asks for none: each axle's as Had, the car as read, holds it (the
 *  very limit its tuned wheels were tuned to, where they hold it to within what their names round off), or, where the
 *  call gives the axle a tyre (Tyres, ApplyTyres's report), as Car holds it on that tyre. */
void KeepLimits(const FCar& Had, const FCar& Car, const TSharedPtr<FJsonObject>& Tyres, FTuneTargets& Targets);

/** Whether Name ends in a tuning's _C<stiffness>_F<friction> or _G<graph tag>_F<friction>. */
bool IsTunedName(const FString& Name);

/** A tuned value at the precision its class name carries, so a class reused by name holds exactly the value asked. */
double NamePrecision(double Value);

/** Where a tuned wheel's Blueprint goes: Folder/Name, a child of Parent (the class a tuned wheel was tuned from). */
struct FTunedWheelPlace
{
    UClass* Parent = nullptr;
    FString Name;
    FString PackagePath;
    FTunedRecord Record; // kept with the wheel when it is made
};
FTunedWheelPlace PlaceTunedWheel(UClass& Parent, const FString& Folder, const FWheel& W);

/** Whether the Blueprint can be there, writing nothing and looking nothing up before the path is judged: inside the
 *  caller's paths and a package name the engine takes, and there a wheel made from Parent holding W's slip force and
 *  friction (reused as it is) or room for a new one; false with Why and Code (PATH_NOT_PERMITTED, ENGINE_CONTENT,
 *  INVALID_PATH, ASSET_ALREADY_EXISTS: something else there, or that wheel changed since it was made). */
bool CanHoldTunedWheel(const FTunedWheelPlace& Place, const FWheel& W, FString& Why, FString& Code);

/** The tuned wheel W's class at Place: the one already there as it is (never written again: other cars may run it;
 *  saved when its package has unsaved changes or no file, as a compile whose save failed leaves it), else a new one
 *  with W's slip force (cornering stiffness, or graph) and friction on its defaults, saved (bOutMade). bOutSaved: this
 *  call saved it. Null with Why and Code (the package's own refusal, PACKAGE_ERROR, CREATE_FAILED, SAVE_FAILED, or
 *  ASSET_ALREADY_EXISTS for what CanHoldTunedWheel refuses). */
UClass* TunedWheel(const FTunedWheelPlace& Place, const FWheel& W, bool& bOutMade, bool& bOutSaved, FString& Why, FString& Code);

/** Where each of Car's tuned wheels goes (wheelClassPath, else its class's own folder), Planned (Car tuned) holding
 *  each wheel's values at the precision its class name carries (a graph no further than rounding from the one the wheel
 *  has is that one, KeepSameGraph): every place judged by CanHoldTunedWheel before any Blueprint is made, false with Why
 *  and Code at the first refused (CREATE_FAILED: a wheel class not loaded). */
bool PlanTunedWheels(const TSharedPtr<FJsonObject>& Payload, const FCar& Car, const FTuning& Tuning, FCar& Planned, TArray<FTunedWheelPlace>& Places, FString& Why, FString& Code);

/** Points wheel setup Index of Movement at Class. */
void SetWheelClass(UActorComponent& Movement, int32 Index, UClass* Class);
} // namespace McpVehicle
