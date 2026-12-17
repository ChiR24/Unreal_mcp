// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Misc/FrameRate.h"

class AActor;

namespace McpCoverage
{
struct FBeat;
struct FCoverPlan;
struct FRun;
struct FScene;
struct FSetup;

namespace CoverageReport
{
/** The coverage plan as the action reports it: shots, cuts, the side taken, and the solver's evidence. */
TSharedPtr<FJsonObject> DescribePlan(const FScene& Scene, const TArray<FBeat>& Beats, const TArray<FSetup>& Setups, const TArray<FRun>& Runs,
                                     const FCoverPlan& Plan, const TMap<int32, AActor*>& Cameras, const FFrameRate& Display);
} // namespace CoverageReport
} // namespace McpCoverage
