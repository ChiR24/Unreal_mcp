// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "RacingLine/McpRacingTrack.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class APawn;
class FBoolProperty;
class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UPrimitiveComponent;
class UWorld;

// manage_ai measure_racing_car: a Chaos wheeled vehicle's own limits, measured by driving it in Play rather than
// assumed. The car is lifted onto a flat pad far above the level (3 km square, with the physical material of the ground
// it stood on) and driven through a test programme by its own inputs: a full-throttle run to its top speed (the
// acceleration it reaches at each speed), a coast-down with neither pedal to half of it (the road load, fitted as c0 + c2 v^2), a full stop (braking at each speed), a constant-steer ramp on a circle until
// its lateral acceleration stops rising or it slides (the cornering grip it sustains), and a speed sweep that holds half
// that grip while it learns how much path curvature each unit of shaped steering (after the car's own input curve) gives at each speed (Chaos's speed-sensitive
// steering curve, its Ackermann and the tyres' understeer in one map). It is then put back where it was. The result is
// the car plan_racing_line takes (its car field) and the rear axle the driver steers from.
namespace McpRacingMeasure
{
enum class EStage : uint8 { Settle, Accel, Coast, Brake, Grip, Map, Done };

struct FRun : TSharedFromThis<FRun>
{
	TWeakObjectPtr<UEngineWireSubsystem> Bridge;
	TSharedPtr<FMcpBridgeWebSocket> Socket;
	FString RequestId;
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<APawn> Car;
	TWeakObjectPtr<UObject> Movement;
	TWeakObjectPtr<UPrimitiveComponent> Body;
	TWeakObjectPtr<AActor> Pad;
	FTransform Home;
	FVector PadTop = FVector::ZeroVector;
	FVector PlacedAt = FVector::ZeroVector;  // where Place last put the car
	int32 Placings = 0;
	double PadHalf = 150000.0;
	double Lift = 50.0;          // the car's origin above the ground it stands on
	bool bTicked = true;
	FBoolProperty* NeedsController = nullptr;
	bool bNeededController = false;
	FString Surface;
	McpRacingSteer::FShape Shape;  // how the car shapes its steering input...
	TArray<double> Undo;           // ...and the input for each 1/200 of shaped steering

	EStage Stage = EStage::Settle, Next = EStage::Accel;
	double StageAt = 0.0, LastAt = -1.0, LastCourse = 0.0, CourseRate = 0.0, WallDeadline = 0.0;
	double Top = 0.0, Grip = 0.0, Gain = 0.0, Steer = 0.2, PeakAt = 0.0, Peak = 0.0;
	bool bTopReached = false;
	FString AccelEnd, CoastEnd, GripEnd, MapEnd, Error;
	TArray<FVector2D> AccelRun, CoastRun, BrakeRun, Lateral, Gains;  // (s, cm/s) / (s, cm/s2) / (cm/s, 1/cm per unit steer)
	TArray<double> WheelX;  // actor-local X of each wheel...
	TArray<bool> WheelSteers;  // ...and whether it steers

	/** One frame of the programme; false once it has ended. */
	bool Tick();
	/** Puts the car on the pad at (Along, Across) from its centre, heading +X, at rest. */
	void Place(double Along, double Across);
	/** Starts Stage after a settle at rest. */
	void Begin(EStage Stage);
	/** Restores the car and the level and answers. */
	void Finish();
	void Drive(float Throttle, float Brake, float Steering);
	TSharedPtr<FJsonObject> Report() const;
};

/** Calls a vehicle movement component's input function (SetThrottleInput ...) by name, with one float or bool. */
void Input(UObject* Movement, const TCHAR* Function, float Value = 0.f);
} // namespace McpRacingMeasure
