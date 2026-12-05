// Copyright (c) 2025 EngineWire Contributors
// A room's probe world and the walks asked on it (McpInteriorNav.cpp), for the engine in the loop (McpInteriorLoop.cpp)
// and audit_interior's reach rule.
#pragma once

#include "Domains/Environment/Interiors/McpInterior.h"
#include "Domains/Navigation/McpNavProbe.h"

namespace McpInterior::Nav
{
/** How far short of a solid the nav mesh may stop: the radius rounded up to whole cells, and the cell a solid touches. */
double Standoff(const FRoom& Room);
/** Where a person stands outside each door, a standoff clear of the wall, for each door where that is on the mesh. */
TArray<FVector> DoorStarts(const McpNavProbe::FProbe& Probe, const FRoom& Room);
/** The probe world for the room's agent with its walls, cut where its doors open (Check.NarrowDoors: those cut wider than
    they are, to the gap the agent walks through); false with Check.Why. */
bool Begin(McpNavProbe::FProbe& Probe, const FRoom& Room, FNavCheck& Check);
/** The room's floor no door reaches on the mesh as built, as rectangles in whole cm from the room's corner. */
TArray<FIntRect> Unreached(const McpNavProbe::FProbe& Probe, const FRoom& Room);
/** Per footprint asked: whether a path from a door ends along its front (Front) or any side. */
void Judge(const McpNavProbe::FProbe& Probe, const FRoom& Room, const TArray<McpBoxSat::FFootprint>& Feet, const TArray<bool>& Front,
           const TArray<bool>& Asked, FNavCheck& Check);
} // namespace McpInterior::Nav
