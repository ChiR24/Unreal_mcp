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
namespace
{
// What the registry holds for Package: false when it lists nothing there.
bool ReadListed(IAssetRegistry& Registry, const FString& Package, EHop& OutHop, FString& OutTarget)
{
	TArray<FAssetData> Assets;
	Registry.GetAssetsByPackageName(FName(*Package), Assets, false);
	OutHop = EHop::None;
	for (const FAssetData& Asset : Assets)
	{
		if (!Asset.IsRedirector())
		{
			continue;
		}
		FString Destination;
		if (!Asset.GetTagValue(FName(TEXT("DestinationObject")), Destination))
		{
			OutHop = EHop::Unread; // listed as a redirector with no destination read: where it leads is unknown
			continue;
		}
		if (Destination != TEXT("None"))
		{
			OutTarget = FPackageName::ObjectPathToPackageName(McpContentReference::UnwrapExportText(Destination));
			OutHop = EHop::Leads;
			return true;
		}
	}
	return Assets.Num() > 0;
}
} // namespace

EHop Read(const FString& Package, FString& OutTarget)
{
	OutTarget.Reset();
	if (Package.IsEmpty())
	{
		return EHop::None;
	}
	// A redirector in memory is read first: it may be newer than anything the registry or the disk holds.
	const FString ObjectPath = Package + TEXT(".") + FPackageName::GetShortName(Package);
	if (const UObjectRedirector* Loaded = FindObject<UObjectRedirector>(nullptr, *ObjectPath))
	{
		OutTarget = Loaded->DestinationObject ? Loaded->DestinationObject->GetOutermost()->GetName() : FString();
		return OutTarget.IsEmpty() ? EHop::None : EHop::Leads;
	}
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	EHop Hop = EHop::None;
	if (ReadListed(Registry, Package, Hop, OutTarget) || FindPackage(nullptr, *Package))
	{
		return Hop;
	}
	// Listed nowhere and not loaded: nothing is there, or a file the registry has not read yet. Its header is read now.
	FString Filename;
	if (!FPackageName::DoesPackageExist(Package, &Filename))
	{
		return EHop::None;
	}
	Registry.ScanFilesSynchronous({Filename}, true);
	return ReadListed(Registry, Package, Hop, OutTarget) ? Hop : EHop::Unread;
}

EVerdict Follow(const FString& Package, TFunctionRef<bool(const FString&)> Permits)
{
	FString Hop = Package;
	for (int32 Index = 0; Index <= MaxHops; ++Index)
	{
		FString Next;
		const EHop Step = Read(Hop, Next);
		if (Step != EHop::Leads)
		{
			return Step == EHop::Unread ? EVerdict::Unread : EVerdict::Ends;
		}
		if (Index == MaxHops)
		{
			return EVerdict::TooLong;
		}
		if (!Permits(Next))
		{
			return EVerdict::LeavesPaths;
		}
		Hop = Next;
	}
	return EVerdict::TooLong;
}
} // namespace McpRedirectChain
