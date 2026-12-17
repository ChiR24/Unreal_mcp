// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticRooms.h"
#include "Domains/Audio/Acoustics/McpAcousticTrace.h"

#if WITH_DEV_AUTOMATION_TESTS
// Rooms the acoustics tests trace and segment without a level (defined in McpAcousticTests.cpp).
namespace McpAcousticTestCases
{
/** A closed box room [0, Size] traced exactly: every wall surface 0. */
McpAcousticTrace::FTrace BoxRoom(const FVector& Size);

/** A grid of air; with bShell, closed by a one-cell solid shell all round, as a real room is. */
McpAcousticRooms::FGrid Grid(int32 X, int32 Y, int32 Z, bool bShell = true);

/** A wall across the grid at AtX, with a doorway Y in [DoorY0, DoorY1) up to DoorZ1; the shell stays. */
void Wall(McpAcousticRooms::FGrid& Out, int32 AtX, int32 DoorY0, int32 DoorY1, int32 DoorZ1);
} // namespace McpAcousticTestCases
#endif
