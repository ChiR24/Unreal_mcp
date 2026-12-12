#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Core/Security/McpReplyJudge.h"
#include "Foundation/BridgeHelpers/Security/McpContentReference.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/PackageName.h"

namespace McpHandlerUtils
{
bool HeldPackage(const FString& Package)
{
	return McpCapabilityPrincipal::ActiveRequestPermitsReference(Package);
}

bool HeldFolder(const FString& Folder)
{
	const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
	return HeldPackage(Folder) || (Caller && Caller->AllowedPathPrefixes.ContainsByPredicate([&Folder](const FString& Prefix)
	{
		return McpCapabilityAuthorization::IsPathWithinPrefix(Prefix, Folder);
	}));
}

bool HeldText(const FString& Text)
{
	if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		return true;
	}
	for (const FString& Rooted : McpContentReference::EmbeddedRootedPaths(Text))
	{
		// Each read by the map or package it answers to, as the reply judge reads it (McpReplyJudge): an actor's own file
		// beside a level by that level's map, one whose canonical form cannot be trusted (traversal) as outside, one under
		// no mounted root ("/2" in prose) as naming no content.
		const FString Package = McpReplyJudge::PackageOf(Rooted);
		const FString Owner = Package.IsEmpty() ? FString() : McpReplyJudge::AnswersTo(Package);
		int32 Slash = INDEX_NONE;
		const FString Root = Owner.Mid(1).FindChar(TEXT('/'), Slash) ? Owner.Left(Slash + 1) : Owner;
		const bool bMounted = McpContentReference::IsUnderFixedRoot(Owner) || FPackageName::MountPointExists(Root + TEXT("/"));
		if (Owner.IsEmpty() || (bMounted && !HeldFolder(Owner)))
		{
			return false;
		}
	}
	return true;
}

void GetHeldAssets(const IAssetRegistry& Registry, const FARFilter& Filter, TArray<FAssetData>& OutAssets)
{
	Registry.GetAssets(Filter, OutAssets);
	if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		OutAssets.RemoveAll([](const FAssetData& Asset) { return !HeldPackage(Asset.PackageName.ToString()); });
	}
}

void GetHeldSubPaths(const IAssetRegistry& Registry, const FString& Path, TArray<FString>& OutPaths, bool bRecurse)
{
	Registry.GetSubPaths(Path, OutPaths, bRecurse);
	if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		OutPaths.RemoveAll([](const FString& Folder) { return !HeldFolder(Folder); });
	}
}
} // namespace McpHandlerUtils
