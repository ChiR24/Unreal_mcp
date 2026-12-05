// McpCapabilitySwitches.h — availability.switches: integrations a person turns on for a project, never automation.
//
// A record that names a switch belongs to an opt-in integration (Epic's Unreal MCP from UE 5.8 is the first). While its
// switch is off the record is not part of EngineWire's catalog: search, the describe listings, completions and the
// catalog resource leave it out, an exact describe of it says how to turn it on, and execute refuses it with
// SWITCHED_OFF. A switch is read from a project setting and the editor's environment, both out of automation's reach
// (the plugin's own settings section is refused to every tool), so a model can neither see nor turn on what is off.

#pragma once

#include "CoreMinimal.h"

struct FMcpCapabilityRecord;

namespace McpCapabilitySwitches
{
/** Whether the switch is on now. An unknown name is off (fail closed). Any thread. */
bool IsOn(const FString& Name);

/** How a person turns the switch on, for describe and execute's refusal. */
FString HowToTurnOn(const FString& Name);

/** Every switch a record may name. */
TArray<FString> Known();
}

/** The first switch availability.switches names that is off, else empty. */
FString McpSwitchedOff(const FMcpCapabilityRecord& Record);

/** Whether discovery lists the record: none of its switches is off. */
inline bool McpIsListed(const FMcpCapabilityRecord& Record) { return McpSwitchedOff(Record).IsEmpty(); }
