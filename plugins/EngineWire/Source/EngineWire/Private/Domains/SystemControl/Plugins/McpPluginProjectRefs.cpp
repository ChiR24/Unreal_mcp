// Copyright (c) 2025 EngineWire Contributors
//
// The project file's plugin references that enable_plugin and disable_plugin write beyond the engine's own
// SetPluginEnabled: a reference limited to some build targets, and EngineWire's bridge plugins switched together with
// the engine plugin each one links (one needing a plugin this engine install lacks left off); and why a disable would
// not hold.

#include "Domains/SystemControl/McpSystemPrivate.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/Paths.h"
#include "ProjectDescriptor.h"

namespace McpSystemControlHandlers {
namespace {
bool IsEngineWire(const FPluginReferenceDescriptor& Each) { return Each.Name == TEXT("EngineWire"); }

// A bridge: off by default, needing EngineWire, and led by the engine plugin it links (its first other reference).
const FPluginReferenceDescriptor* BridgeLead(const IPlugin& Plugin)
{
	const TArray<FPluginReferenceDescriptor>& Refs = Plugin.GetDescriptor().Plugins;
	if (Plugin.IsEnabledByDefault(true) || !Refs.ContainsByPredicate(&IsEngineWire))
	{
		return nullptr;
	}
	return Refs.FindByPredicate([](const FPluginReferenceDescriptor& Each) { return !IsEngineWire(Each); });
}
} // namespace

void McpDescribePluginState(const IPlugin& Plugin, FJsonObject& Row)
{
	Row.SetBoolField(TEXT("enabled"), Plugin.IsEnabled());
	const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject();
	const FPluginReferenceDescriptor* Ref = Project ? Project->Plugins.FindByPredicate(
		[&Plugin](const FPluginReferenceDescriptor& Each) { return Each.Name == Plugin.GetName(); }) : nullptr;
	if (Ref)
	{
		Row.SetBoolField(TEXT("projectEnabled"), Ref->bEnabled);
		if (Ref->TargetAllowList.Num() > 0)
		{
			TArray<FString> Names;
			for (const EBuildTargetType Target : Ref->TargetAllowList) Names.Add(LexToString(Target));
			Row.SetArrayField(TEXT("projectTargets"), McpHandlerUtils::ToJsonStringArray(Names));
		}
	}
}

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


TArray<FString> McpBridgeMissingPlugins(const FPluginDescriptor& Bridge)
{
	TArray<FString> Missing;
	for (const FPluginReferenceDescriptor& Each : Bridge.Plugins)
	{
		if (Each.bEnabled && !Each.bOptional && !IsEngineWire(Each) && !IPluginManager::Get().FindPlugin(Each.Name).IsValid())
		{
			Missing.Add(Each.Name);
		}
	}
	return Missing;
}

FMcpBridgeSwitch McpSwitchPluginBridges(const FString& PluginName, bool bEnable, FString& OutError)
{
	FMcpBridgeSwitch Out;
	TArray<FString>& Switched = Out.Switched;
	for (const TSharedRef<IPlugin>& Bridge : IPluginManager::Get().GetDiscoveredPlugins())
	{
		const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject(); // a new one after each reference written
		const TArray<FPluginReferenceDescriptor>& Refs = Bridge->GetDescriptor().Plugins;
		const FPluginReferenceDescriptor* Lead = BridgeLead(*Bridge);
		if (!Lead)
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
		// A project that enables a plugin whose required plugins the engine cannot find stops the next start (a dialog to
		// disable it, else the editor closes; an unattended start just fails), so a bridge needing one this install lacks
		// stays off.
		const TArray<FString> Missing = bEnable ? McpBridgeMissingPlugins(Bridge->GetDescriptor()) : TArray<FString>();
		if (Missing.Num() > 0)
		{
			Out.LeftOff.Emplace(Bridge->GetName(), Missing);
			continue;
		}
		// For the editor alone, where a bridge runs: enabled for every target it carried the plugins it needs into the packaged game.
		FText Fail;
		FString Why;
		bool bWritten = false;
		if (bEnable ? !McpWritePluginReference(Bridge->GetName(), {EBuildTargetType::Editor}, bWritten, Why)
		            : !IProjectManager::Get().SetPluginEnabled(Bridge->GetName(), false, Fail))
		{
			OutError = FString::Printf(TEXT("EngineWire's %s plugin, which goes with %s, could not be %s: %s"), *Bridge->GetName(), *PluginName,
				bEnable ? TEXT("enabled") : TEXT("disabled"), bEnable ? *Why : *Fail.ToString());
			return Out;
		}
		Switched.Add(Bridge->GetName());
	}
	FText Fail;
	if (Switched.Num() > 0 && IProjectManager::Get().IsCurrentProjectDirty() && !IProjectManager::Get().SaveCurrentProjectToDisk(Fail))
	{
		OutError = Fail.ToString();
	}
	return Out;
}

FString McpNoteBridges(FJsonObject& Result, const FMcpBridgeSwitch& Bridges)
{
	FString Note;
	if (Bridges.Switched.Num() > 0)
	{
		Result.SetArrayField(TEXT("bridgePlugins"), McpHandlerUtils::ToJsonStringArray(Bridges.Switched));
		Note = FString::Printf(TEXT(" EngineWire's %s, which links it, is switched with it in the project file and loads or drops at the editor's next start."),
			*FString::Join(Bridges.Switched, TEXT(" and ")));
		if (Bridges.Switched.Contains(TEXT("EngineWireGameFeatures")) && Result.GetBoolField(TEXT("enabled")))
		{
			Note += TEXT(" Until the project has a Game Feature the engine logs an error at each start, that the Asset Manager has no entry "
				"for GameFeatureData; create_plugin with template game_feature adds it.");
		}
	}
	TArray<TSharedPtr<FJsonValue>> LeftOff;
	for (const TPair<FString, TArray<FString>>& Each : Bridges.LeftOff)
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("bridge"), Each.Key);
		Row->SetArrayField(TEXT("missingPlugins"), McpHandlerUtils::ToJsonStringArray(Each.Value));
		LeftOff.Add(MakeShared<FJsonValueObject>(Row));
		Note += FString::Printf(TEXT(" EngineWire's %s, which links it, stays off: it also needs %s, which this engine install does not have, so the "
			"project would stop at the next start with it on; its actions stay unavailable."), *Each.Key, *FString::Join(Each.Value, TEXT(" and ")));
	}
	if (LeftOff.Num() > 0)
	{
		Result.SetArrayField(TEXT("bridgesLeftOff"), LeftOff);
	}
	return Note;
}

// The plugins that list PluginName and load now, or at the next start: as the project file asks, else as they load now.
// EngineWire's bridges are left out on request (they are switched with the plugin they list, McpSwitchPluginBridges).
static TArray<FString> McpPluginListers(const FString& PluginName, bool bNextStart, bool bBridges)
{
	TArray<FString> Listers;
	const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject();
	for (const TSharedRef<IPlugin>& Other : IPluginManager::Get().GetDiscoveredPlugins())
	{
		const bool bLists = Other->GetDescriptor().Plugins.ContainsByPredicate(
			[&PluginName](const FPluginReferenceDescriptor& Each) { return Each.bEnabled && Each.Name == PluginName; });
		if (!bLists || Other->GetName() == PluginName || (!bBridges && BridgeLead(*Other)))
		{
			continue;
		}
		const FPluginReferenceDescriptor* Ref = bNextStart && Project ? Project->Plugins.FindByPredicate(
			[&Other](const FPluginReferenceDescriptor& Each) { return Each.Name == Other->GetName(); }) : nullptr;
		if (Ref ? Ref->bEnabled : Other->IsEnabled())
		{
			Listers.Add(Other->GetName());
		}
	}
	Listers.Sort();
	return Listers;
}

bool McpPluginOnForAnother(const FString& PluginName)
{
	return McpPluginListers(PluginName, false, true).Num() > 0;
}

FString McpPluginKeptOnBy(const FString& PluginName)
{
	// The engine turns on every plugin that a plugin it loads lists (optional or not), whatever the project file says
	// of it. EngineWire's bridges that list it are switched off with it (McpSwitchPluginBridges), so they keep nothing on.
	const TArray<FString> Keepers = McpPluginListers(PluginName, true, false);
	if (Keepers.Num() == 0)
	{
		return FString();
	}
	return FString::Printf(TEXT("Plugin '%s' would load again at the next start: %s list%s it, and the engine turns on every plugin a "
	                            "loading plugin lists, whatever the project file says. %s Nothing was written."),
		*PluginName, *FString::Join(Keepers, TEXT(", ")), Keepers.Num() == 1 ? TEXT("s") : TEXT(""),
		Keepers.Contains(TEXT("EngineWire")) ? TEXT("It loads wherever EngineWire does.") : TEXT("Disable those first (get_plugin_info lists them)."));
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
