// Copyright (c) 2025 EngineWire Contributors
//
// The project file's plugin references that enable_plugin and disable_plugin write beyond the engine's own
// SetPluginEnabled: a reference limited to some build targets, and EngineWire's bridge plugins switched together with
// the engine plugin each one links.

#include "Domains/SystemControl/McpSystemPrivate.h"

#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/Paths.h"
#include "ProjectDescriptor.h"

namespace McpSystemControlHandlers {
namespace {
bool IsEngineWire(const FPluginReferenceDescriptor& Each) { return Each.Name == TEXT("EngineWire"); }
} // namespace

bool McpSaveProjectDescriptor(FProjectDescriptor& Descriptor, FString& OutError)
{
	const FString ProjectFile = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
	FText FailReason;
	// Read back before the editor takes it: LoadProjectFile opens a modal dialog when a file does not load.
	FProjectDescriptor Written;
	if (!Descriptor.Save(ProjectFile, FailReason) || !Written.Load(ProjectFile, FailReason))
	{
		OutError = FailReason.ToString();
		return false;
	}
	IProjectManager::Get().LoadProjectFile(ProjectFile);
	return true;
}

bool McpWritePluginReference(const FString& PluginName, const TArray<EBuildTargetType>& Targets, bool& bOutChanged,
                             FString& OutError)
{
	const FProjectDescriptor* Current = IProjectManager::Get().GetCurrentProject();
	if (!Current)
	{
		OutError = TEXT("No project is loaded.");
		return false;
	}
	FProjectDescriptor Descriptor = *Current;
	FPluginReferenceDescriptor* Ref = Descriptor.Plugins.FindByPredicate(
		[&PluginName](const FPluginReferenceDescriptor& Each) { return Each.Name == PluginName; });
	bOutChanged = !Ref || !Ref->bEnabled || Ref->TargetAllowList != Targets;
	if (!bOutChanged)
	{
		return true;
	}
	if (!Ref)
	{
		Ref = &Descriptor.Plugins.Add_GetRef(FPluginReferenceDescriptor(PluginName, true));
		// As the editor writes one, so its "Project file is out of date" prompt has nothing to update.
		if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName))
		{
			Ref->SupportedTargetPlatforms = Plugin->GetDescriptor().SupportedTargetPlatforms;
			Ref->MarketplaceURL = Plugin->GetDescriptor().MarketplaceURL;
		}
	}
	Ref->bEnabled = true;
	Ref->TargetAllowList = Targets;
	return McpSaveProjectDescriptor(Descriptor, OutError);
}


TArray<FString> McpSwitchPluginBridges(const FString& PluginName, bool bEnable, FString& OutError)
{
	TArray<FString> Switched;
	const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject();
	for (const TSharedRef<IPlugin>& Bridge : IPluginManager::Get().GetDiscoveredPlugins())
	{
		// A bridge: off by default, needing EngineWire, and led by the engine plugin it links (its first other reference).
		const TArray<FPluginReferenceDescriptor>& Refs = Bridge->GetDescriptor().Plugins;
		const FPluginReferenceDescriptor* Lead = Refs.FindByPredicate([](const FPluginReferenceDescriptor& Each) { return !IsEngineWire(Each); });
		if (Bridge->IsEnabledByDefault(true) || !Refs.ContainsByPredicate(&IsEngineWire) || !Lead)
		{
			continue;
		}
		// On with its lead plugin; off with any plugin it needs, since an enabled bridge would turn that plugin back on.
		const bool bMatch = bEnable ? Lead->Name == PluginName
		                            : Refs.ContainsByPredicate([&PluginName](const FPluginReferenceDescriptor& Each) { return Each.Name == PluginName; });
		const FPluginReferenceDescriptor* Ref = !bMatch || !Project ? nullptr : Project->Plugins.FindByPredicate(
			[&Bridge](const FPluginReferenceDescriptor& Each) { return Each.Name == Bridge->GetName(); });
		if (!bMatch || (Ref && Ref->bEnabled) == bEnable)
		{
			continue;
		}
		FText Fail;
		if (!IProjectManager::Get().SetPluginEnabled(Bridge->GetName(), bEnable, Fail))
		{
			OutError = FString::Printf(TEXT("EngineWire's %s plugin, which goes with %s, could not be %s: %s"), *Bridge->GetName(), *PluginName,
				bEnable ? TEXT("enabled") : TEXT("disabled"), *Fail.ToString());
			return Switched;
		}
		Switched.Add(Bridge->GetName());
	}
	FText Fail;
	if (Switched.Num() > 0 && IProjectManager::Get().IsCurrentProjectDirty() && !IProjectManager::Get().SaveCurrentProjectToDisk(Fail))
	{
		OutError = Fail.ToString();
	}
	return Switched;
}

bool McpRefreshPluginReference(const IPlugin& Plugin, bool& bOutRefreshed, FString& OutError)
{
	bOutRefreshed = false;
	const FProjectDescriptor* Current = IProjectManager::Get().GetCurrentProject();
	if (!Current)
	{
		return true;
	}
	FProjectDescriptor Descriptor = *Current;
	FPluginReferenceDescriptor* Ref = Descriptor.Plugins.FindByPredicate(
		[&Plugin](const FPluginReferenceDescriptor& Each) { return Each.Name == Plugin.GetName(); });
	const FPluginDescriptor& Own = Plugin.GetDescriptor();
	if (!Ref || !Ref->bEnabled || (Ref->SupportedTargetPlatforms == Own.SupportedTargetPlatforms && Ref->MarketplaceURL == Own.MarketplaceURL))
	{
		return true;
	}
	// The reference kept, with the two fields the prompt's Update copies from the plugin. The engine's SetPluginEnabled
	// is not used: it drops a reference that only repeats the plugin's default, and the project file then lost its line.
	Ref->SupportedTargetPlatforms = Own.SupportedTargetPlatforms;
	Ref->MarketplaceURL = Own.MarketplaceURL;
	bOutRefreshed = McpSaveProjectDescriptor(Descriptor, OutError);
	return bOutRefreshed;
}
} // namespace McpSystemControlHandlers
