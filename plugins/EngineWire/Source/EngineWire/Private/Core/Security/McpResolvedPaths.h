#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// The game-thread half of path confinement. The pre-queue gate runs on a socket thread without the engine's mounted
// roots, so it holds to the prefixes a value that is an absolute content path (whole, as export text, or written inside
// a longer value), and a relative value under a key named for a path. A handler reads more than that: a relative path
// under any key ("TeamB/SM_Rock" is /Game/TeamB/SM_Rock, "Game/TeamB/SM_Rock" and "Engine/X" root at their mount), a
// file inside a content folder as its package, and it follows a redirector to where it points. So just before a
// handler or a script step runs, every value of the request, under any key and any JSON object key, is resolved here
// the way handlers resolve it, and what names content must lie inside the active principal's prefixes.
//
// A relative value names content when its first segment is a mount, or when a package or folder is at the path it
// roots to under /Game; a file path when it lies in a mounted content folder. A bare name is left to the resolvers
// that read names (McpCapabilityPrincipal::ActiveRequestPermitsReference): only the handler knows whether one is a
// reference or the name of something new. Any other value is free text and passes.
namespace McpResolvedPaths
{
// Empty when the active principal (McpCapabilityPrincipal::ActiveRequestPrincipal) is not path-restricted, or every
// value names content inside its prefixes; otherwise why the request is refused (PATH_NOT_PERMITTED). Game thread only.
FString Refusal(const TSharedPtr<FJsonObject>& Payload);

// The error code a refusal is answered with.
const TCHAR* RefusalCode();
} // namespace McpResolvedPaths
