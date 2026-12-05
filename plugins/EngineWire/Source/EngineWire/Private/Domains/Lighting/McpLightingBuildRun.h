#pragma once

#include "CoreMinimal.h"
#include "LightingBuildOptions.h"

// build_lighting's run of the editor's own lighting build (Build > Build Lighting Only), without blocking the game thread.
// The call used ULevelEditorSubsystem::BuildLightMaps on 5.3+ and FEditorBuildUtils::EditorBuild before: both spin the
// build on the game thread until it ends, so the editor froze for the whole bake and nothing could stop it. This starts
// GEditor->BuildLighting, as the editor's menu does on every 5.x version, lets the editor tick it, and reports once it
// has ended; a cancel stops it as the build notification's Cancel button does.
namespace McpLightingBuildRun
{
struct FEnded
{
    bool bBuilt = false;      // Lightmass finished and reported success
    bool bApplied = false;    // the built lighting was applied to the level
    bool bCancelled = false;  // stopped by Cancel before it finished
    double Seconds = 0.0;
};

// Starts the build at Quality. OnProgress runs every few seconds while it builds, OnEnded once it has ended (built and
// applied, failed, cancelled, or built and waiting for the editor's Apply Now), both on the game thread.
// Returns the way to stop it, or an empty function with OutError when it could not start.
TFunction<void()> Start(ELightingBuildQuality Quality, TFunction<void(double Seconds)> OnProgress,
    TFunction<void(const FEnded&)> OnEnded, FString& OutError);
}
