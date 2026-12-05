// Copyright (c) 2025 EngineWire Contributors
//
// verify_ugc_pack checks a project plugin as a mod or DLC pack. make_ugc_pack fills one: the game assets asked for are
// copied into it with the game content they hard-reference (as the editor's Advanced Copy does, references between the
// copies pointed at the copies, the game's own assets left as they are), and every plugin the pack's content uses is
// listed among its dependencies. The pack is checked after.

#include "Ugc/McpUgc.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperations.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "IAssetTools.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "PluginDescriptor.h"

namespace McpUgc
{
namespace
{
bool UgcRefuse(UEngineWireSubsystem& Bridge, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FString& RequestId, const FString& Text, const TCHAR* Code)
{
	Bridge.SendAutomationError(Socket, RequestId, Text, Code);
	return true;
}

// The packs this editor has: enabled project plugins that can hold content.
TSharedPtr<IPlugin> UgcPack(const FString& Name)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Name);
	return Plugin.IsValid() && Plugin->IsEnabled() && Plugin->CanContainContent() && Plugin->GetLoadedFrom() == EPluginLoadedFrom::Project ? Plugin : nullptr;
}

// The game packages asked for and the game packages they hard-reference, each with its place in the pack.
TMap<FString, FString> UgcCopies(const TArray<FString>& Packages, const FString& Mount, bool bDependencies)
{
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	TMap<FString, FString> Out;
	TArray<FString> Open = Packages;
	while (!Open.IsEmpty())
	{
		const FString Package = Open.Pop();
		if (Out.Contains(Package))
		{
			continue;
		}
		Out.Add(Package, Mount + Package.RightChop(6));
		TArray<FName> Dependencies;
		if (bDependencies)
		{
			Registry.GetDependencies(FName(*Package), Dependencies, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::FDependencyQuery(UE::AssetRegistry::EDependencyQuery::Hard));
		}
		for (const FName Dependency : Dependencies)
		{
			if (Dependency.ToString().StartsWith(TEXT("/Game/")))
			{
				Open.Add(Dependency.ToString());
			}
		}
	}
	return Out;
}
} // namespace

bool HandleVerifyUgcPack(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Name = GetJsonStringField(Payload, TEXT("pluginName"));
	const FFacts Facts = ReadFacts(Name);
	if (!Facts.bFound)
	{
		return UgcRefuse(Bridge, Socket, RequestId, FString::Printf(TEXT("No enabled plugin named '%s' (create_plugin makes one)."), *Name), TEXT("PLUGIN_NOT_FOUND"));
	}
	const TSharedPtr<FJsonObject> Result = Verify(Facts);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("UGC pack %s checked (%d packages): %s."), *Name, Facts.Packages,
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleMakeUgcPack(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Name = GetJsonStringField(Payload, TEXT("pluginName"));
	const TSharedPtr<IPlugin> Plugin = UgcPack(Name);
	if (!Plugin.IsValid())
	{
		return UgcRefuse(Bridge, Socket, RequestId, FString::Printf(TEXT("No content plugin of this project named '%s' (create_plugin makes one)."), *Name), TEXT("PLUGIN_NOT_FOUND"));
	}
	const FString Mount = Plugin->GetMountedAssetPath();
	TArray<FString> Asked;
	const TArray<TSharedPtr<FJsonValue>>* Assets = nullptr;
	for (const TSharedPtr<FJsonValue>& Each : Payload->TryGetArrayField(TEXT("assets"), Assets) ? *Assets : TArray<TSharedPtr<FJsonValue>>())
	{
		const FString Package = FPackageName::ObjectPathToPackageName(Each->AsString());
		if (!Package.StartsWith(TEXT("/Game/")) || !FPackageName::DoesPackageExist(Package))
		{
			return UgcRefuse(Bridge, Socket, RequestId, FString::Printf(TEXT("%s is no game asset (/Game/...) on disk: only the game's own content is copied into a pack."), *Each->AsString()), TEXT("ASSET_NOT_FOUND"));
		}
		Asked.AddUnique(Package);
	}
	const TMap<FString, FString> Copies = UgcCopies(Asked, Mount, GetJsonBoolField(Payload, TEXT("includeDependencies"), true));
	// A restricted caller copies only from and into its own paths, and changes only a pack inside them.
	if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Mount / Name))
	{
		return UgcRefuse(Bridge, Socket, RequestId, FString::Printf(TEXT("The pack %s is outside this caller's paths. Nothing was copied."), *Mount), TEXT("PATH_NOT_PERMITTED"));
	}
	for (const TPair<FString, FString>& Each : Copies)
	{
		if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Each.Key) || !McpCapabilityPrincipal::ActiveRequestPermitsPath(Each.Value))
		{
			return UgcRefuse(Bridge, Socket, RequestId, FString::Printf(TEXT("%s is outside this caller's paths. Nothing was copied."), *Each.Key), TEXT("PATH_NOT_PERMITTED"));
		}
		if (FPackageName::DoesPackageExist(Each.Value))
		{
			return UgcRefuse(Bridge, Socket, RequestId, FString::Printf(TEXT("%s is already in the pack: nothing was copied."), *Each.Value), TEXT("DESTINATION_EXISTS"));
		}
	}
	// A failure after the copy began takes every copy it made back out, so the pack is as it was.
	const auto Abandon = [&Copies]()
	{
		for (const TPair<FString, FString>& Each : Copies)
		{
			if (FPackageName::DoesPackageExist(Each.Value) || FindPackage(nullptr, *Each.Value))
			{
				McpSafeOperations::McpDeleteAssetAndFile(Each.Value);
			}
		}
	};
	if (!Copies.IsEmpty() && !FAssetToolsModule::GetModule().Get().AdvancedCopyPackages(Copies, /*bForceAutosave=*/true))
	{
		Abandon();
		return UgcRefuse(Bridge, Socket, RequestId, TEXT("The copy into the pack failed (see the AssetTools log); the copies made were taken back out."), TEXT("COPY_FAILED"));
	}
	FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().ScanPathsSynchronous({Mount}, /*bForceRescan=*/true);
	TArray<TSharedPtr<FJsonValue>> Copied, Added;
	for (const TPair<FString, FString>& Each : Copies)
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("from"), Each.Key);
		Row->SetStringField(TEXT("to"), Each.Value);
		Copied.Add(MakeShared<FJsonValueObject>(Row));
	}
	if (GetJsonBoolField(Payload, TEXT("declareDependencies"), true))
	{
		FPluginDescriptor Descriptor = Plugin->GetDescriptor();
		for (const FString& Used : PluginsUsed(PackagesUnder(Mount), Name))
		{
			if (!Descriptor.Plugins.ContainsByPredicate([&Used](const FPluginReferenceDescriptor& Each) { return Each.Name == Used; }))
			{
				Descriptor.Plugins.Add(FPluginReferenceDescriptor(Used, true));
				Added.Add(MakeShared<FJsonValueString>(Used));
			}
		}
		FText Fail;
		if (!Added.IsEmpty() && !Plugin->UpdateDescriptor(Descriptor, Fail))
		{
			Abandon();
			return UgcRefuse(Bridge, Socket, RequestId, FString::Printf(TEXT("%s's descriptor could not be written (%s), so the copies were taken back out."), *Name, *Fail.ToString()), TEXT("WRITE_FAILED"));
		}
	}
	const TSharedPtr<FJsonObject> Result = Verify(ReadFacts(Name));
	Result->SetArrayField(TEXT("copied"), Copied);
	Result->SetArrayField(TEXT("dependenciesAdded"), Added);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("UGC pack %s filled (%d copied, %d dependencies added): %s."), *Name, Copied.Num(), Added.Num(),
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpUgc
