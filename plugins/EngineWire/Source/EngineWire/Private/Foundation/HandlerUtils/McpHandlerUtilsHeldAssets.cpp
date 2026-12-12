#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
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
		// Each read by its package as the reply judge reads it (McpReplyJudge): one whose canonical form cannot be trusted
		// (traversal) counts as outside, one under no mounted root ("/2" in prose) names no content.
		const FString Canonical = McpCanonicalizeContentPath(Rooted, false);
		FString Package = Canonical.IsEmpty() ? FString() : FPackageName::ObjectPathToPackageName(Canonical);
		while (Package.Len() > 1 && Package.EndsWith(TEXT("/")))
		{
			Package.LeftChopInline(1);
		}
		int32 Slash = INDEX_NONE;
		const FString Root = Package.Mid(1).FindChar(TEXT('/'), Slash) ? Package.Left(Slash + 1) : Package;
		const bool bMounted = McpContentReference::IsUnderFixedRoot(Package) || FPackageName::MountPointExists(Root + TEXT("/"));
		if (Package.IsEmpty() || (bMounted && !HeldFolder(Package)))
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
