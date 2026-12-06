// Copyright (c) 2025 EngineWire Contributors
//
// A UGC pack's facts from the engine: its descriptor (content, modules, dependencies, engine version, game feature),
// its packages in the asset registry and what each one references (plugins used, missing packages, editor-only code)
// or is referenced by from outside the pack (hard references from the game).

#include "Ugc/McpUgc.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Dom/JsonObject.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PluginDescriptor.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

namespace McpUgc
{
namespace
{
IAssetRegistry& UgcRegistry()
{
	return FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
}

TArray<FName> UgcReferences(FName Package, UE::AssetRegistry::EDependencyQuery Query, bool bReferencers)
{
	TArray<FName> Out;
	const UE::AssetRegistry::FDependencyQuery Flags(Query);
	if (bReferencers)
	{
		UgcRegistry().GetReferencers(Package, Out, UE::AssetRegistry::EDependencyCategory::Package, Flags);
	}
	else
	{
		UgcRegistry().GetDependencies(Package, Out, UE::AssetRegistry::EDependencyCategory::Package, Flags);
	}
	return Out;
}

void UgcContent(FFacts& Out, const TSharedRef<IPlugin>& Plugin)
{
	UgcRegistry().ScanPathsSynchronous({Out.Mount}, /*bForceRescan=*/true);
	TArray<FAssetData> Assets;
	UgcRegistry().GetAssetsByPath(FName(*Out.Mount.LeftChop(1)), Assets, /*bRecursive=*/true);
	bool bFeatureData = false;
	for (const FAssetData& Asset : Assets)
	{
		const FString Package = Asset.PackageName.ToString();
		bFeatureData |= MCP_ASSET_DATA_GET_CLASS_PATH(Asset).EndsWith(TEXT("GameFeatureData"));
		if (Asset.IsRedirector())
		{
			Out.Findings.Add({TEXT("redirector"), Package});
		}
		if (const UPackage* Loaded = FindPackage(nullptr, *Package); Loaded && Loaded->IsDirty())
		{
			Out.Findings.Add({TEXT("unsaved_assets"), Package});
		}
		// The cook drops an export that is editor only (its package, outer, class or super chain), as the save does.
		const UObject* Object = Asset.IsRedirector() ? nullptr : Asset.GetAsset();
		bool bEditorOnly = Object && IsEditorOnlyObject(Object, /*bCheckRecursive=*/true);
		if (Object && !bEditorOnly)
		{
			ForEachObjectWithPackage(Object->GetPackage(), [&bEditorOnly](UObject* Each) { bEditorOnly |= Each->IsA<UClass>() && IsEditorOnlyObject(Each, true); return !bEditorOnly; }, MCP_GET_OBJECTS_NO_NESTED);
		}
		if (bEditorOnly)
		{
			Out.Findings.Add({TEXT("editor_only_content"), Package});
		}
	}
	const TArray<FName> Packages = PackagesUnder(Out.Mount);
	Out.Packages = Packages.Num();
	for (const FName Package : Packages)
	{
		for (const FName Dependency : UgcReferences(Package, UE::AssetRegistry::EDependencyQuery::Game, false))
		{
			const FString Name = Dependency.ToString();
			// Game dependencies only: what the cooked game loads (editor-only references are stripped by the cook).
			const FString Shown = Package.ToString() + TEXT(" -> ") + Name;
			const UPackage* Script = Name.StartsWith(TEXT("/Script/")) ? FindPackage(nullptr, *Name) : nullptr;
			if (Script && Script->HasAnyPackageFlags(PKG_EditorOnly))
			{
				Out.Findings.Add({TEXT("editor_only_content"), Shown});
			}
			else if (!Name.StartsWith(TEXT("/Script/")) && !Name.StartsWith(Out.Mount) && !FPackageName::DoesPackageExist(Name))
			{
				Out.Findings.Add({TEXT("broken_reference"), Shown});
			}
		}
		for (const FName Referencer : UgcReferences(Package, UE::AssetRegistry::EDependencyQuery::Hard, true))
		{
			const FString Name = Referencer.ToString();
			if (!Name.StartsWith(Out.Mount) && !Name.StartsWith(TEXT("/Temp/")))
			{
				Out.Findings.Add({TEXT("game_references_pack"), Name + TEXT(" -> ") + Package.ToString()});
			}
		}
	}
	Out.Used = PluginsUsed(Packages, Out.Name);
	for (const FString& Used : Out.Used)
	{
		if (!Out.Declared.Contains(Used))
		{
			Out.Findings.Add({TEXT("undeclared_dependency"), Used});
		}
	}
	if (Out.bGameFeature && !bFeatureData)
	{
		Out.Findings.Add({TEXT("game_feature_data_missing"), Out.Mount + Out.Name});
	}
	if (Assets.IsEmpty())
	{
		Out.Findings.Add({TEXT("empty_pack"), Out.Mount});
	}
}
} // namespace

FString OwnerPlugin(const FString& PackageName)
{
	FString Root;
	const bool bScript = PackageName.StartsWith(TEXT("/Script/"));
	PackageName.RightChop(bScript ? 8 : 1).Split(TEXT("/"), &Root, nullptr);
	Root = Root.IsEmpty() ? PackageName.RightChop(bScript ? 8 : 1) : Root;
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
	{
		const bool bOwns = bScript ? Plugin->GetDescriptor().Modules.ContainsByPredicate([&Root](const FModuleDescriptor& Each) { return Each.Name.ToString() == Root; })
			: Plugin->CanContainContent() && Plugin->GetMountedAssetPath() == TEXT("/") + Root + TEXT("/");
		if (bOwns)
		{
			return Plugin->GetName();
		}
	}
	return FString();
}

TArray<FName> PackagesUnder(const FString& Mount)
{
	TArray<FAssetData> Assets;
	UgcRegistry().GetAssetsByPath(FName(*Mount.LeftChop(1)), Assets, /*bRecursive=*/true);
	TArray<FName> Out;
	for (const FAssetData& Asset : Assets)
	{
		Out.AddUnique(Asset.PackageName);
	}
	return Out;
}

TArray<FString> PluginsUsed(const TArray<FName>& Packages, const FString& Pack)
{
	TArray<FString> Out;
	for (const FName Package : Packages)
	{
		for (const FName Dependency : UgcReferences(Package, UE::AssetRegistry::EDependencyQuery::Game, false))
		{
			const FString Owner = OwnerPlugin(Dependency.ToString());
			if (!Owner.IsEmpty() && Owner != Pack)
			{
				Out.AddUnique(Owner);
			}
		}
	}
	Out.Sort();
	return Out;
}

// A game feature plugin names its initial state in its .uplugin (BuiltInInitialFeatureState), a field the descriptor
// keeps only in the JSON it was read from: read from the file, so a pack outside a GameFeatures folder is known too.
bool DeclaresFeatureState(const IPlugin& Plugin)
{
	FString Text;
	TSharedPtr<FJsonObject> Json;
	return FFileHelper::LoadFileToString(Text, *Plugin.GetDescriptorFileName()) &&
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) && Json.IsValid() &&
		Json->HasField(TEXT("BuiltInInitialFeatureState"));
}

FFacts ReadFacts(const FString& PluginName)
{
	FFacts Out;
	Out.Name = PluginName;
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
	Out.bFound = Plugin.IsValid() && Plugin->IsEnabled();
	if (!Out.bFound)
	{
		return Out;
	}
	const FPluginDescriptor& Descriptor = Plugin->GetDescriptor();
	Out.Folder = Plugin->GetBaseDir();
	Out.Mount = Plugin->CanContainContent() ? Plugin->GetMountedAssetPath() : FString();
	Out.VersionName = Descriptor.VersionName;
	Out.bGameFeature = DeclaresFeatureState(*Plugin) || Out.Folder.Contains(TEXT("/GameFeatures/"));
	for (const FPluginReferenceDescriptor& Each : Descriptor.Plugins)
	{
		Out.Declared.Add(Each.Name);
		const TSharedPtr<IPlugin> Dependency = IPluginManager::Get().FindPlugin(Each.Name);
		if (Each.bEnabled && !Each.bOptional && (!Dependency.IsValid() || !Dependency->IsEnabled()))
		{
			Out.Findings.Add({TEXT("dependency_not_in_game"), Each.Name});
		}
	}
	if (Plugin->GetLoadedFrom() != EPluginLoadedFrom::Project)
	{
		Out.Findings.Add({TEXT("not_project_plugin"), Out.Folder});
	}
	for (const FModuleDescriptor& Module : Descriptor.Modules)
	{
		Out.Findings.Add({TEXT("code_module"), Module.Name.ToString()});
	}
	FEngineVersion Version;
	if (!Descriptor.EngineVersion.IsEmpty() && FEngineVersion::Parse(Descriptor.EngineVersion, Version)
		&& FEngineVersion::GetNewest(FEngineVersion::CompatibleWith(), Version, nullptr) != EVersionComparison::Neither)
	{
		Out.Findings.Add({TEXT("engine_mismatch"), Descriptor.EngineVersion});
	}
	TArray<FString> Releases;
	IFileManager::Get().FindFiles(Releases, *(FPaths::ProjectDir() / TEXT("Releases") / TEXT("*")), /*Files=*/false, /*Directories=*/true);
	Releases.Sort(&ReleaseBefore);
	Out.Release = Releases.IsEmpty() ? FString() : Releases.Last();
	if (Releases.IsEmpty())
	{
		Out.Findings.Add({TEXT("no_release_base"), FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Releases"))});
	}
	if (Out.Mount.IsEmpty())
	{
		Out.Findings.Add({TEXT("not_content_plugin"), PluginName});
		return Out;
	}
	UgcContent(Out, Plugin.ToSharedRef());
	return Out;
}
} // namespace McpUgc
