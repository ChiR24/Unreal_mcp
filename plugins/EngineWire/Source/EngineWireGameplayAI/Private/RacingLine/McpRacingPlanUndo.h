// Copyright (c) 2025 EngineWire Contributors
//
// What plan_racing_line has changed so far, and putting it back when a later step fails: the line Blueprint it made
// (deleted) or changed, each driver Blueprint a behaviour was authored into (put back to its snapshot and saved again),
// and the steering values it tuned on class defaults and placed drivers. The line actor itself is placed in one undo
// step of its own, undone by the request.

#pragma once

#include "CoreMinimal.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"

class UBlueprint;

namespace McpRacingActions
{
struct FPlanUndo
{
	UBlueprint* NewLine = nullptr;
	TArray<TPair<UBlueprint*, McpBlueprintBehaviour::FSnapshot>> Authored;

	/** Takes a Blueprint's snapshot before its first edit of this call. */
	void Snapshot(UBlueprint* Blueprint);

	/** Keeps an object's steering values (RacingSteerGains, RacingSteerInverse, RacingRearAxle) before they are tuned. */
	void Keep(UObject* Object);

	/** Puts everything back, newest first. */
	void PutBack();

private:
	struct FKept
	{
		TWeakObjectPtr<UObject> Object;
		TArray<double> Gains, Inverse;
		double Axle = 0.0;
		bool bAxle = false;
	};
	TArray<FKept> Kept;
};
} // namespace McpRacingActions
