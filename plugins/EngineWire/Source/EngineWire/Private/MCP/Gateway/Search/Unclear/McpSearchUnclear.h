#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpCapabilityStore;
struct FMcpDiscoveryQuery;

// Search ranks whatever is nearest, so a job nothing here does came back looking like any other page: "send an email"
// answered with a sound's attenuation. This judges the first row on its own terms, not against the rows below it, and
// says when it does not clearly do what was asked. It never says that nothing does: a request worded in a way the
// catalogue is not can miss a capability that fits, so the rows stay, with what to do when none of them is right.
namespace McpSearchUnclear
{
/** Result, a finished first page of a query, with noClearMatch (what to do about it) ahead of its rows when the first of
 *  them is not clearly what was asked; kept in the capability gap log as well, when bKeep. Any other result is left as
 *  it is. */
TSharedPtr<FJsonObject> Judge(const TSharedPtr<FJsonObject>& Result, const FMcpDiscoveryQuery& Input, const FMcpCapabilityStore& Store, bool bKeep);
} // namespace McpSearchUnclear
