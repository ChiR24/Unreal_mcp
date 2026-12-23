#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// What a Python script did that capabilities already do, and what they do not (McpPythonCoverage.cpp).
//
// A script's editor calls are the reflected functions it calls by their Python names (a UFunction's ScriptName, or
// its name, as Python spells it: SetActorLabel is set_actor_label), so a call to list.append or print is not one. Each
// call is looked up in the capability catalog by its words through search's own ranking, and taken as covered when
// the first capability is a clear first (the runner-up scores at most McpSearchConfidentRatioPercent of it, as for a
// search's confident hit). Every run is kept in the capability gap log (Saved/EngineWire/CapabilityGaps.jsonl):
// its purpose, the calls no capability matched (the gaps to build) and the capabilities that did what the script did
// (the ones a caller passed by), which system_control list_capability_gaps reads back.
namespace McpPythonCoverage
{
/** The Python names of the reflected functions Code calls, once each in order of first call, at most 64. */
TArray<FString> EditorCalls(const FString& Code);

/** The search words for a Python call name: set_actor_scale3d is "set actor scale". */
FString CallQuery(const FString& Call);

/** Each of Calls the catalog clearly covers, as {call, capability, does}, into Covered; the rest into Uncovered. */
void Cover(const TArray<FString>& Calls, TArray<TSharedPtr<FJsonValue>>& Covered, TArray<FString>& Uncovered);

/** Appends one run to the capability gap log. */
void RecordRun(const FString& Purpose, const FString& CodeSha256, bool bSucceeded,
	const TArray<TSharedPtr<FJsonValue>>& Covered, const TArray<FString>& Uncovered);

/** Appends one search no capability clearly matched, with the ids of its first rows: what callers asked for by name and
 *  did not find, which a Python run alone never shows. Any thread (search answers off the game thread). */
void RecordSearch(const FString& Query, const TArray<FString>& Nearest);

/** system_control list_capability_gaps: the log summed up, the uncovered calls first by how often scripts made them, the
 *  unclear searches by how often they were asked. */
bool HandleListGaps(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPythonCoverage
