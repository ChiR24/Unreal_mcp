// Copyright (c) 2025 EngineWire Contributors
// A describe that names one member of a folded family by the member's own action (manage_gas set_effect_stacking, which
// configure_gameplay_effect took in as setting stacking) answers that member alone, as it did before the family was
// folded: the parameters every member reads and its own, its examples and its when-to-use lines, with the selector pinned
// in the execute call. The whole family is the describe by its capability id. Search points a family's row here when
// the request names one member (Search/McpSearchMember.h). A family's contract lists every member's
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

/** A record's examples as describe shows them: each input is the call itself. The action an example was recorded under
 *  is not a parameter (the call names its own, and another inside params is refused), so it is left out; what a folded
 *  old name pins is put in, and a family's example names its member by the selector. One example a call, the one that
 *  says more of what it answers with. All new objects. */
TArray<TSharedPtr<FJsonValue>> McpExampleCalls(const FMcpCapabilityRecord& Record);

/** The member's examples out of its family's (Family may be null): those that name it by the selector or by an action
 *  that runs it, each as the call the scoped contract's nextCall sends (the member pinned, no action), one per call,
 *  with the example the member's own record wrote first. Another member's example, and one that sends a parameter
 *  this member does not read, is left out. All new objects: the record's examples are not changed. */
TArray<TSharedPtr<FJsonValue>> McpMemberExamples(
	const TArray<TSharedPtr<FJsonValue>>* Family, const FMcpCapabilityRecord& Record, const FString& Value);
