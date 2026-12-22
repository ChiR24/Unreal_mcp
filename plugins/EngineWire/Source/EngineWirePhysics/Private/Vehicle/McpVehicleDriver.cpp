// Copyright (c) 2025 EngineWire Contributors
//
// The vehicle driver as a behaviour recipe (McpVehicleDriver.h), with plain engine nodes and the car's own movement
// component calls only, so it drives in a packaged game with no plugin code.

#include "Vehicle/McpVehicleDriver.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"

namespace McpVehicle
{
namespace
{
using namespace McpRecipeSteps;
const FString DriverCategory = TEXT("Vehicle Driver");
const TCHAR* const DrivePrimitiveLib = TEXT("/Script/Engine.PrimitiveComponent");
const TCHAR* const DriveSceneLib = TEXT("/Script/Engine.SceneComponent");
const TCHAR* const MovementLib = TEXT("/Script/ChaosVehicles.ChaosVehicleMovementComponent");
// the movement compile_vehicle reads and tunes (McpVehicleRead.h)
const TCHAR* const WheeledMovementClass = TEXT("/Script/ChaosVehicles.ChaosWheeledVehicleMovementComponent");

FString DMul(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Multiply_DoubleDouble"), A, B); }
FString DAdd(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Add_DoubleDouble"), A, B); }
FString DSub(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Subtract_DoubleDouble"), A, B); }
FString DDot(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Dot_VectorVector"), A, B); }
FString DClamp(FWriter& W, const FString& Value, const FString& Lo, const FString& Hi)
{
    return W.Pure(TEXT("FClamp"), MathLib, {{TEXT("Value"), Value}, {TEXT("Min"), Lo}, {TEXT("Max"), Hi}});
}
FString DRot(FWriter& W, const FString& Body) { return W.Pure(TEXT("K2_GetComponentRotation"), DriveSceneLib, {{TEXT("self"), Body}}); }

/** Variable eased toward Raw over 0.3 s of the tick's DeltaSeconds. */
void Smooth(FWriter& W, const TCHAR* Variable, const FString& Raw)
{
    const FString Rate = W.Pure(TEXT("FMin"), MathLib, {{TEXT("A"), W.Op(TEXT("Divide_DoubleDouble"), TEXT("$drive_tick_event.DeltaSeconds"), TEXT("0.3"))}, {TEXT("B"), TEXT("1.0")}});
    const FString Was = W.Get(Variable);
    W.Set(Variable, DAdd(W, Was, DMul(W, DSub(W, Raw, Was), Rate)));
}

FSteps DriveBegin()
{
    FWriter W(TEXT("db"), TEXT("$drive_begin.then"));
    const FString Car = W.Get(DriverVars::Car);
    W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Car}}));
    // the car's root as a primitive and its wheeled movement, read here, never held in the editor: a Blueprint car's
    // construction script makes its components anew whenever it reruns (a pure cast: a root that is none leaves
    // DriveBody empty)
    const FString ToPrimitive = W.Id();
    const TSharedPtr<FJsonObject> CastStep = W.S.Node(ToPrimitive, TEXT("Cast"));
    CastStep->SetStringField(TEXT("targetClass"), DrivePrimitiveLib), CastStep->SetBoolField(TEXT("pure"), true);
    W.S.Link(W.Pure(TEXT("K2_GetRootComponent"), ActorClass, {{TEXT("self"), Car}}), FWriter::PinOf(ToPrimitive, TEXT("Object")));
    W.Set(DriverVars::Body, FWriter::PinOf(ToPrimitive, TEXT("AsPrimitiveComponent")));
    W.Set(DriverVars::Movement, W.Pure(TEXT("GetComponentByClass"), ActorClass, {{TEXT("self"), Car}, {TEXT("ComponentClass"), WheeledMovementClass}}));
    const FString Body = W.Get(DriverVars::Body), Movement = W.Get(DriverVars::Movement);
    W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Movement}}));
    W.Call(TEXT("SetRequiresControllerForInputs"), MovementLib, {{TEXT("self"), Movement}, {TEXT("bRequiresController"), TEXT("false")}});
    W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Body}}));
    const FString Fwd = W.Pure(TEXT("GetForwardVector"), MathLib, {{TEXT("InRot"), DRot(W, Body)}});
    W.Call(TEXT("SetPhysicsLinearVelocity"), DrivePrimitiveLib,
           {{TEXT("self"), Body}, {TEXT("NewVel"), W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), Fwd}, {TEXT("B"), W.Get(DriverVars::Speed)}})}, {TEXT("bAddToCurrent"), TEXT("false")}, {TEXT("BoneName"), TEXT("None")}});
    return W.S;
}

FSteps DriveTick()
{
    FWriter W(TEXT("dt"), TEXT("$drive_tick.then"));
    const FString Body = W.Get(DriverVars::Body), Movement = W.Get(DriverVars::Movement);
    W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Movement}}));
    W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Body}}));
    const FString Rot = DRot(W, Body);
    const FString Fwd = W.Pure(TEXT("GetForwardVector"), MathLib, {{TEXT("InRot"), Rot}}), Right = W.Pure(TEXT("GetRightVector"), MathLib, {{TEXT("InRot"), Rot}});
    const FString Up = W.Pure(TEXT("GetUpVector"), MathLib, {{TEXT("InRot"), Rot}});
    const FString Vel = W.CallFor(TEXT("GetPhysicsLinearVelocity"), DrivePrimitiveLib, {{TEXT("self"), Body}, {TEXT("BoneName"), TEXT("None")}});
    const FString Spin = W.Pure(TEXT("GetPhysicsAngularVelocityInDegrees"), DrivePrimitiveLib, {{TEXT("self"), Body}, {TEXT("BoneName"), TEXT("None")}});
    const FString U = DDot(W, Vel, Fwd), V = DDot(W, Vel, Right), R = DDot(W, Spin, Up);
    // speed held: throttle below it, brake above it, full at a metre per second off
    const FString Off = DMul(W, DSub(W, W.Get(DriverVars::Speed), U), TEXT("0.01"));
    W.Call(TEXT("SetThrottleInput"), MovementLib, {{TEXT("self"), Movement}, {TEXT("Throttle"), DClamp(W, Off, TEXT("0.0"), TEXT("1.0"))}});
    W.Call(TEXT("SetBrakeInput"), MovementLib, {{TEXT("self"), Movement}, {TEXT("Brake"), DClamp(W, DMul(W, Off, TEXT("-1.0")), TEXT("0.0"), TEXT("1.0"))}});
    // the schedule's entry for the time since Play began, none before it starts
    const FString Since = DSub(W, W.Pure(TEXT("GetGameTimeSinceCreation"), TEXT("/Script/Engine.Actor"), {{TEXT("self"), W.Self()}}), W.Get(DriverVars::StartSeconds));
    const FString Last = W.Op(TEXT("Subtract_IntInt"), W.Pure(TEXT("Array_Length"), ArrayLib, {{TEXT("TargetArray"), W.Get(DriverVars::Steer)}}), TEXT("1"));
    const FString Index = W.Pure(TEXT("Clamp"), MathLib, {{TEXT("Value"), W.Pure(TEXT("FTrunc"), MathLib, {{TEXT("A"), W.Op(TEXT("Divide_DoubleDouble"), Since, W.Get(DriverVars::StepSeconds))}})}, {TEXT("Min"), TEXT("0")}, {TEXT("Max"), Last}});
    const FString Entry = W.At(DriverVars::Steer, Index);
    const FString Steer = W.Pure(TEXT("SelectFloat"), MathLib, {{TEXT("A"), Entry}, {TEXT("B"), TEXT("0.0")}, {TEXT("bPickA"), W.Op(TEXT("Greater_DoubleDouble"), Since, TEXT("0.0"))}});
    W.Call(TEXT("SetSteeringInput"), MovementLib, {{TEXT("self"), Movement}, {TEXT("Steering"), Steer}});
    // what a Play test reads: u, r (deg/s), u r / g and the sideslip, smoothed
    Smooth(W, DriverVars::ForwardSpeed, U);
    Smooth(W, DriverVars::YawRate, R);
    Smooth(W, DriverVars::LateralG, W.Op(TEXT("Divide_DoubleDouble"), DMul(W, U, DMul(W, R, TEXT("0.017453292519943295"))), W.Get(DriverVars::Gravity)));
    Smooth(W, DriverVars::SideSlip, W.Pure(TEXT("DegAtan2"), MathLib, {{TEXT("Y"), V}, {TEXT("X"), U}}));
    return W.S;
}

TSharedPtr<FJsonValue> DriveHook(const TCHAR* Id, const TCHAR* Event)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("id"), Id);
    Out->SetStringField(TEXT("event"), Event);
    return MakeShared<FJsonValueObject>(Out);
}
} // namespace

TSharedPtr<FJsonObject> DriverRecipe(const FDrive& Drive)
{
    TArray<TSharedPtr<FJsonValue>> Variables = {
        Variable(DriverVars::Car, TEXT("Object:/Script/Engine.Actor"), FString(), true, DriverCategory),
        // set at BeginPlay from DriveCar
        Variable(DriverVars::Body, TEXT("Object:/Script/Engine.PrimitiveComponent"), FString(), false, DriverCategory),
        Variable(DriverVars::Movement, FString(TEXT("Object:")) + MovementLib, FString(), false, DriverCategory),
        Variable(DriverVars::Speed, TEXT("Double"), Num(Drive.Speed), true, DriverCategory),
        Reals(DriverVars::Steer, Drive.Steer, DriverCategory),
        Variable(DriverVars::StartSeconds, TEXT("Double"), Num(Drive.StartSeconds), true, DriverCategory),
        Variable(DriverVars::StepSeconds, TEXT("Double"), Num(Drive.StepSeconds), true, DriverCategory),
        Variable(DriverVars::Gravity, TEXT("Double"), Num(Drive.Gravity), true, DriverCategory),
        Variable(DriverVars::ForwardSpeed, TEXT("Double"), TEXT("0.0"), false, DriverCategory),
        Variable(DriverVars::YawRate, TEXT("Double"), TEXT("0.0"), false, DriverCategory),
        Variable(DriverVars::LateralG, TEXT("Double"), TEXT("0.0"), false, DriverCategory),
        Variable(DriverVars::SideSlip, TEXT("Double"), TEXT("0.0"), false, DriverCategory)};
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("description"), TEXT("Vehicle driver: holds a Chaos car's speed and steps its steering input through a schedule, writing the yaw rate and lateral acceleration it reaches."));
    Out->SetStringField(TEXT("tag"), DriverTag);
    Out->SetArrayField(TEXT("variables"), Variables);
    Out->SetArrayField(TEXT("hooks"), {DriveHook(TEXT("drive_begin"), TEXT("ReceiveBeginPlay")), DriveHook(TEXT("drive_tick"), TEXT("ReceiveTick"))});
    TArray<TSharedPtr<FJsonValue>> Graph = DriveBegin().Out;
    Graph.Append(DriveTick().Out);
    Out->SetArrayField(TEXT("eventGraph"), Graph);
    return Out;
}
} // namespace McpVehicle
