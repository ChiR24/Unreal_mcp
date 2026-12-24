// Copyright (c) 2025 EngineWire Contributors
// A folded family's whole contract holds every member's parameters, outputs and examples: 45,000 characters for
// add_behaviour and 38,000 for edit_graph, of which a call needs one member's few. A describe of a family longer than
// the caller's maxBytes answers as an index instead: what every member takes, and a row a member with what it does, what
// it requires, the names of its own parameters and its nextCall, the describe that shows the member whole
// (McpNativeGatewayDescribeMember.h). A family named after one of its members (control_actor.get_transform) answers that
// member whole, the others as the index.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpCapabilityRecord;

/** The characters a family's contract may take before describe answers the index, when the caller sends no maxBytes. */
inline constexpr int32 McpFamilyContractChars = 12000;

/** Cuts Contract (a family's whole contract, a fresh object) down to that index when it is longer than MaxChars. A record
 *  that is no family, and a contract that fits, stay as they are. Nothing the record holds is changed. False where the
 *  index came out no shorter (a family of few, one of them long): the caller makes the whole contract again. */
bool McpIndexLongFamily(const TSharedPtr<FJsonObject>& Contract, const FMcpCapabilityRecord& Record, int32 MaxChars);
