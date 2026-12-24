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
	Unread,      // a package on the way is on disk but could not be read: whether it redirects is unknown
};

enum class EHop : uint8
{
	None,   // no redirector is there (nothing is, or content that is not one)
	Leads,  // a redirector, pointing at OutTarget's package
	Unread, // a package is on disk that neither the registry nor memory could read
};

// What is at Package: the registry keeps a redirector's destination as its DestinationObject tag (export text), and a
// redirector made in this session is read from memory. A package on disk that the registry has not read yet (asset
// discovery still running after the editor starts, a file copied in since) is read from its file first, so a
// redirector there is never taken for the end of a chain.
EHop Read(const FString& Package, FString& OutTarget);

// Follows the redirectors from Package (Package itself is not judged) and asks Permits of each package on the way.
ENGINEWIRE_API EVerdict Follow(const FString& Package, TFunctionRef<bool(const FString&)> Permits);
} // namespace McpRedirectChain
