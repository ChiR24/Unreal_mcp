// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Underwater/McpAirReach.h"

class APhysicsVolume;
class FJsonObject;
class FJsonValue;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;
class AActor;

namespace McpWater
{
struct FBody;
}

// build_environment verify_underwater and setup_swimming. A Character swims only inside a physics volume marked
// bWaterVolume (UCharacterMovementComponent::UpdateCharacterStateBeforeMovement); the Water plugin's bodies draw the
// water but add no such volume. The verifier samples the space around the level's water volumes into solid, water and
// air cells (McpAirReach) and finds where a swimmer drowns: water sealed from air, and water deeper than half a breath.
namespace McpUnderwater
{
/** What a swimmer can do, read from a Character Blueprint (or the engine's defaults). */
struct FSwimmer
{
	double SwimSpeed = 300.0;   // UCharacterMovementComponent::MaxSwimSpeed
	double RadiusCm = 34.0;     // capsule radius: the gaps it fits through
	double BreathSeconds = 0.0; // the Oxygen behaviour's MaxOxygen, 0 when it has none
	bool bCanSwim = true;       // NavAgentProps.bCanSwim (CanEverSwim)
	bool bHasOxygen = false;
	FString Name;
};

/** Reads the swimmer from a Character Blueprint path; false with OutError when it is none. */
bool ReadSwimmer(const FString& BlueprintPath, FSwimmer& Out, FString& OutError);

/** The physics volumes a character swims in. */
TArray<APhysicsVolume*> WaterVolumes(UWorld* World);

struct FSampled
{
	McpAirReach::FGrid Grid;
	FVector Origin = FVector::ZeroVector;  // the centre of cell (0, 0, 0)
	FVector At(int32 Cell) const
	{
		const FIntVector C = Grid.Coords(Cell);
		return Origin + FVector(C.X, C.Y, C.Z) * Grid.CellCm;
	}
};

/** The volumes' bounds, one cell larger on every side, sampled every CellCm: a cell is solid where a sphere of the
 *  swimmer's radius hits blocking geometry, water inside a water volume, else air. False when it would pass MaxCells. */
bool Sample(UWorld* World, const TArray<APhysicsVolume*>& Volumes, double CellCm, double RadiusCm, int32 MaxCells, FSampled& Out);

struct FJudged
{
	TSharedPtr<FJsonObject> Result;
	FString Message;    // the reply's sentence, or why the judging could not run
	FString ErrorCode;  // set when it could not
	bool bOk = false;   // no problems
};

/** verify_underwater on the open level with the payload's options; false (with Message and ErrorCode) when it cannot run. */
bool Judge(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FJudged& Out);

// The swim volumes an earlier setup_swimming run made for the body.
TArray<AActor*> Earlier(UWorld* World, const McpWater::FBody& Body);

// Puts the body's swim volumes in the level (replacing Earlier's), adding each label to Made; answers their count.
int32 Fill(UWorld* World, const McpWater::FBody& Body, double ToleranceCm, TArray<TSharedPtr<FJsonValue>>& Made);

bool HandleVerifyUnderwater(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetupSwimming(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpUnderwater
