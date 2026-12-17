// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class AActor;
class ULevelSequence;

namespace McpCameraPath
{
/** Whether the sequence plays Actor itself, a component bound under it, or an attach parent through any active transform
 *  section in its playback range. Such an actor cannot be left in a static clearance proof at its editor pose. */
bool SequenceMovesActor(ULevelSequence& Sequence, AActor& Actor);
} // namespace McpCameraPath
