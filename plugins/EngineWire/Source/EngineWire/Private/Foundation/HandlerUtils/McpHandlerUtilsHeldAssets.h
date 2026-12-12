#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"

class IAssetRegistry;

// The asset registry as the caller of the request running now may see it. A caller held to path prefixes is told of the
// content inside them and the engine's own (/Script, /Engine, an engine plugin's), and of the folders on the way down
// to its prefixes (/Game); another team's packages and folders read as absent. So a listing, a count, a total or an
// audit a handler makes of the project covers only what its caller may see, and a number in its reply can say nothing
// of other content, which the reply funnel (McpReplyScope) cannot tell apart once it is a number. Any other caller, and
// work the editor does outside a request, get the registry as it is. Handlers that enumerate the registry for what a
// reply lists, counts or totals go through these (beside the held worlds in McpHandlerUtilsWorlds.h).
namespace McpHandlerUtils
{
// Whether the active request's caller may be told of Package: always, but for a caller held to path prefixes only
// content inside them and the engine's own.
ENGINEWIRE_API bool HeldPackage(const FString& Package);

// Whether the active request's caller may be told of Folder: as HeldPackage, and a folder above one of its prefixes,
// which a listing shows as the way down to them.
ENGINEWIRE_API bool HeldFolder(const FString& Folder);

// Whether the active request's caller may be told of every content path Text names (a reference's path, a soft path
// kept in a string, prose that names an asset): each as HeldFolder, a path under no mounted root naming no content. A
// handler that finds text in content lists and counts only such text, so its numbers count no other team's assets.
ENGINEWIRE_API bool HeldText(const FString& Text);

// The assets Filter matches (IAssetRegistry::GetAssets), those whose package the caller may not be told of left out.
ENGINEWIRE_API void GetHeldAssets(const IAssetRegistry& Registry, const FARFilter& Filter, TArray<FAssetData>& OutAssets);

// The folders under Path (IAssetRegistry::GetSubPaths), those the caller may not be told of left out.
ENGINEWIRE_API void GetHeldSubPaths(const IAssetRegistry& Registry, const FString& Path, TArray<FString>& OutPaths, bool bRecurse);
} // namespace McpHandlerUtils
