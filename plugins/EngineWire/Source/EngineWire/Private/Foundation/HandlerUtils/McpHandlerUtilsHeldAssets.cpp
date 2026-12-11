#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"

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
