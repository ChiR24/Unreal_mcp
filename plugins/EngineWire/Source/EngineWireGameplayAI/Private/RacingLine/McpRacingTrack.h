// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "RacingLine/McpRacingLine.h"

class AActor;
class FJsonObject;
class FMcpBridgeWebSocket;
class UBlueprint;
class UEngineWireSubsystem;
class USplineComponent;
class UWorld;

// A closed track read from the level for plan_racing_line and verify_racing_line. The track's centre is a closed spline
// (a road spline, a spline actor), sampled every SampleCm; its width is WidthCm times each point's scale Y. A wall or
// barrier inside that width is found by a sideways trace at car height and narrows the side it stands on, and the car's
// half width and a margin come off both sides, so the line solver gets the space the car's centre may use.
namespace McpRacingTrack
{
struct FRead
{
	McpRacingLine::FTrack Track;
	TArray<double> Z;           // ground height of each centre sample
	TArray<double> HalfWidth;   // the road's half width at each sample, before walls and the car
	TArray<int32> Walled;       // samples where a wall narrowed a side, first 64
	int32 WalledCount = 0;
	TArray<int32> Narrow;       // samples where the car does not fit between the walls, first 64
	int32 NarrowCount = 0;
	double SampleCm = 0.0;
	FString Name;
};

struct FOptions
{
	double SampleCm = 200.0;
	double WidthCm = 1000.0;
	double CarWidthCm = 200.0;
	double MarginCm = 25.0;
	double CarHeightCm = 60.0;   // where the sideways traces run, above the ground
};

/** The spline that is the track's centre: the actor's first spline component. Null with Code and Error when the actor is
 *  missing, has none, or its spline is not a closed loop. */
USplineComponent* Centre(UWorld* World, const FString& ActorName, FString& Code, FString& Error);

/** Samples the track. */
FRead Read(UWorld* World, USplineComponent* Spline, const FOptions& Options);

/** The car from the payload: gripG, accelG, brakeG, topSpeedKmh. */
McpRacingLine::FCar Car(const TSharedPtr<FJsonObject>& Payload);

FOptions Options(const TSharedPtr<FJsonObject>& Payload);

/** The 3D point of a line sample: its 2D point at the centre sample's ground height. */
inline FVector At(const FRead& Read, const McpRacingLine::FLine& Line, int32 I)
{
	return FVector(Line.Points[I].X, Line.Points[I].Y, Read.Z[I]);
}
} // namespace McpRacingTrack

// The line in the game: an actor of a Blueprint with a spline component RacingSpline and the RacingLine behaviour
// (Resources/Recipes/AI/RacingLine.json): the spline runs the line, RacingSpeeds holds the speed at each spline point.
namespace McpRacingStore
{
inline const TCHAR* LineTag = TEXT("McpRacingLine");

/** The line Blueprint at Path, made (an Actor Blueprint with a RacingSpline component) when missing, the component
 *  added when it has none. Null with Error when Path holds something else. */
UBlueprint* LineBlueprint(const FString& Path, FString& Error);

/** Sets the float array property Name of Object to Values; false when it has none. */
bool WriteFloats(UObject* Object, const TCHAR* Name, const TArray<double>& Values);

/** Writes the line's points, closed, speeds and pedals into the actor (Modify first). */
void Write(AActor* LineActor, const McpRacingTrack::FRead& Read, const McpRacingLine::FLine& Line);

/** The stored line: its spline's points (world) and speeds. False with Error when the actor holds none. */
bool Read(const AActor* LineActor, TArray<FVector>& Points, TArray<double>& Speeds, FString& Error);
} // namespace McpRacingStore

// How a Chaos vehicle shapes its steering input (McpRacingSteer.cpp).
struct FRichCurve;
namespace McpRacingSteer
{
struct FShape
{
	uint8 Function = 0;  // EInputFunctionType: 0 linear, 1 squared, 2 user curve
	const FRichCurve* Curve = nullptr;
	/** The input the wheels see for Input (-1..1). */
	double Apply(double Input) const;
	FString Name() const;
};

/** The steering shaping of a vehicle movement component (its SteeringInputRate); linear when it has none. */
FShape Read(const UObject* Movement);

/** The input that gives each shaped value k / Steps, k = 0..Steps: the table a driver interpolates to undo the shaping. */
TArray<double> Inverse(const FShape& Shape, int32 Steps = 20);
} // namespace McpRacingSteer

namespace McpRacingActions
{
struct FJudged
{
	TSharedPtr<FJsonObject> Result;
	FString Message;
	FString ErrorCode;
	bool bOk = false;
};

bool Judge(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FJudged& Out);

bool HandleVerifyRacingLine(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMeasureRacingCar(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandlePlanRacingLine(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
/** Removes the tickers of measurements still running (the module is shutting down). */
void StopMeasurements();
} // namespace McpRacingActions
