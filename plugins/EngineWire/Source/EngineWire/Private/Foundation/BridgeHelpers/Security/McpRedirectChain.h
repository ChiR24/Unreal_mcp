#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

// Where a reference to a package really leads: a redirector there stands for content elsewhere, which a load or a
// later save reaches through it. Path confinement follows the chain wherever a reference is judged (a request value
// in Core/Security/McpResolvedPaths, a reference a property write added in McpPropRefGuard), so a redirector inside a
// caller's paths is no door to content outside them. Game thread: it reads the asset registry and loaded redirectors.
namespace McpRedirectChain
{
// A redirector to a redirector is followed this many hops; the editor keeps chains short.
constexpr int32 MaxHops = 8;

enum class EVerdict : uint8
{
	Ends,        // the chain ends (or there is none) with every package on the way permitted
	LeavesPaths, // a package on the way is not permitted
	TooLong,     // still redirecting after MaxHops (a long chain or a loop): where it leads is unchecked
};

// Where a redirector at Package points (its package), or "" when no redirector is there. The registry keeps the
// destination as the DestinationObject tag (export text); a redirector made in this session is read from memory.
FString Target(const FString& Package);

// Follows the redirectors from Package (Package itself is not judged) and asks Permits of each package on the way.
EVerdict Follow(const FString& Package, TFunctionRef<bool(const FString&)> Permits);
} // namespace McpRedirectChain
