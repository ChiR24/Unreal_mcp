#include "Foundation/BridgeHelpers/Security/McpRedirectChain.h"

#include "Foundation/BridgeHelpers/Security/McpContentReference.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"

namespace McpRedirectChain
{
FString Target(const FString& Package)
{
	if (Package.IsEmpty())
	{
		return FString();
	}
	TArray<FAssetData> Assets;
	FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssetsByPackageName(FName(*Package), Assets, false);
	for (const FAssetData& Asset : Assets)
	{
		FString Destination;
		if (Asset.IsRedirector() && Asset.GetTagValue(FName(TEXT("DestinationObject")), Destination) && Destination != TEXT("None"))
		{
			return FPackageName::ObjectPathToPackageName(McpContentReference::UnwrapExportText(Destination));
		}
	}
	const FString ObjectPath = Package + TEXT(".") + FPackageName::GetShortName(Package);
	const UObjectRedirector* Loaded = FindObject<UObjectRedirector>(nullptr, *ObjectPath);
	return Loaded && Loaded->DestinationObject ? Loaded->DestinationObject->GetOutermost()->GetName() : FString();
}

EVerdict Follow(const FString& Package, TFunctionRef<bool(const FString&)> Permits)
{
	FString Hop = Package;
	for (int32 Index = 0; Index < MaxHops; ++Index)
	{
		Hop = Target(Hop);
		if (Hop.IsEmpty())
		{
			return EVerdict::Ends;
		}
		if (!Permits(Hop))
		{
			return EVerdict::LeavesPaths;
		}
	}
	return Target(Hop).IsEmpty() ? EVerdict::Ends : EVerdict::TooLong;
}
} // namespace McpRedirectChain
