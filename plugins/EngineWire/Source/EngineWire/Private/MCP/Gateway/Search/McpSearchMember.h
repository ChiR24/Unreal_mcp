// Copyright (c) 2025 EngineWire Contributors
// search: the one member of a folded family a request names, so the family's row can describe that member next
// (Describe/McpNativeGatewayDescribeMember.h) and a clear first hit can carry that member's signature.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpCapabilityRecord;

/** The one member of a family a request names, as its selector value. A member is named when ContentWords (the
 *  request's content words) hold every word of its action past the verb that the family's own name, domain and family
 *  do not, at least one word that is its own, and more than its verb alone: "remove component" names remove_component,
 *  "add" names nothing, and "script" is not add_construction_script. A member whose own words another member holds too
 *  (append_vertex beside set_vertex_position) is named only with its verb: "move a vertex" names neither. The member
 *  with the most words of its own wins, then the one holding the most of the request. Empty for a request that names
 *  none or two alike, and for the family's own action. Ranking is not this function's. */
FString McpRequestedMember(const FMcpCapabilityRecord& Record, const TArray<FString>& ContentWords);

/** A family's row describes Member (a selector value) next, by that member's action; empty leaves the row. */
void McpPointRowAtMember(FJsonObject& Row, const FMcpCapabilityRecord& Record, const FString& Member);
