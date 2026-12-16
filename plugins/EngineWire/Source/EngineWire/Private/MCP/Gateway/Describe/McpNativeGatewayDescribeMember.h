// Copyright (c) 2025 EngineWire Contributors
// A describe that names one member of a folded family by the member's own action (manage_gas set_effect_stacking, which
// configure_gameplay_effect took in as setting stacking) answers that member alone, as it did before the family was
// folded: the parameters every member reads and its own, its examples and its when-to-use lines, with the selector pinned
// in the execute call. The whole family is the describe by its capability id. A family's contract lists every member's
// parameters (17 KB for edit_graph, about 4 KB for one of its members), and a caller that already named the member it
// wants read all of them.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpCapabilityRecord;

/** The selector value a family's member action pins ("set_effect_stacking": "stacking"). Empty when Action is the
 *  family's own public action, names no member, or the record is no family. */
FString McpDescribedMember(const FMcpCapabilityRecord& Record, const FString& Action);

/** Cuts Contract (a family's whole contract, a fresh object) down to the member that Value of the selector names. Nothing
 *  the record holds is changed: what is cut is replaced by copies. */
void McpScopeContractToMember(const TSharedPtr<FJsonObject>& Contract, const FMcpCapabilityRecord& Record, const FString& Value);

/** search: the one member of a family a request names, as its selector value. A member is named when ContentWords
 *  (the request's content words) hold every word of its action past the verb that the family's own name, domain and
 *  family do not, at least one word that is its own, and more than its verb alone: "remove component" names
 *  remove_component, "add" names nothing, and "script" is not add_construction_script. The member with the most
 *  words of its own wins, then the one holding the most of the request. Empty for a request that names none or two
 *  alike, and for the family's own action. Ranking is not this function's. */
FString McpRequestedMember(const FMcpCapabilityRecord& Record, const TArray<FString>& ContentWords);

/** search: a family's row describes Member (a selector value) next, by that member's action; empty leaves the row. */
void McpPointRowAtMember(FJsonObject& Row, const FMcpCapabilityRecord& Record, const FString& Member);
