// Copyright (c) 2025 EngineWire Contributors
//
// Play tests (McpPlayTests.h): the step a test runs at, so the physics clock keeps up with the game's.

#include "Domains/Play/Tests/McpPlayTests.h"

#include "PhysicsEngine/PhysicsSettings.h"

namespace McpPlayTests
{
double SteppedFps(const FSpec& Spec)
{
    const UPhysicsSettings* Settings = UPhysicsSettings::Get();
    // FChaosScene::SetUpForFrame: the most a frame advances the physics scene
    const double MostPerFrame = Settings->bSubstepping ? Settings->MaxSubsteps * Settings->MaxSubstepDeltaTime : Settings->MaxPhysicsDeltaTime;
    return MostPerFrame > 0.0 ? FMath::Max(Spec.Fps, 1.0 / MostPerFrame) : Spec.Fps;
}
} // namespace McpPlayTests
