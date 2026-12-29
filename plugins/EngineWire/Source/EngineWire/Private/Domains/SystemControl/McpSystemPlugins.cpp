// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"
#include "Domains/SystemControl/McpSystemPrivate.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"

#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/Paths.h"
#include "ProjectDescriptor.h"

namespace
{
// One of Project Settings > Packaging's folder lists (DirectoriesToAlwaysCook, DirectoriesToNeverCook), each folder
// ending in '/'.
TArray<FString> McpPackagingFolders(const TCHAR* ListName)
{
	TArray<FString> Folders = McpShipReadiness::PackagingList(ListName);
	for (FString& Folder : Folders)
	{
		Folder += TEXT("/");
	}
	return Folders;
}

// Every cook takes the folders of "Additional Asset Directories to Cook" unless "Directories to Never Cook" covers them.
// One of a plugin the packaged game leaves out fails that cook: its assets import classes the game does not have.
bool McpAlwaysCooksContentOf(const IPlugin& Plugin)
{
	const FString Root = Plugin.GetMountedAssetPath();
	return Plugin.CanContainContent()
		&& McpPackagingFolders(TEXT("DirectoriesToAlwaysCook")).ContainsByPredicate(
			[&Root](const FString& Folder) { return Folder.StartsWith(Root, ESearchCase::IgnoreCase); })
		&& !McpPackagingFolders(TEXT("DirectoriesToNeverCook")).ContainsByPredicate(
			[&Root](const FString& Folder) { return Root.StartsWith(Folder, ESearchCase::IgnoreCase); });
}

bool McpProjectEnablesPlugin(const FString& PluginName)
{
	const FProjectDescriptor* Current = IProjectManager::Get().GetCurrentProject();
	return Current && Current->Plugins.ContainsByPredicate(
		[&PluginName](const FPluginReferenceDescriptor& Each) { return Each.Name == PluginName && Each.bEnabled; });
}

// Whether a packaged game has the plugin by the project file alone: what lists it lists it for the editor (EngineWire does).
bool McpInGameByProjectAlone(const FString& PluginName)
{
	const FProjectDescriptor* Current = IProjectManager::Get().GetCurrentProject();
	FProjectDescriptor Without = Current ? *Current : FProjectDescriptor();
	const int32 Taken = Without.Plugins.RemoveAll([&PluginName](const FPluginReferenceDescriptor& Each) { return Each.Name == PluginName; });
	return Taken > 0 && McpShipReadiness::InTheGame(*Current).Contains(PluginName) && !McpShipReadiness::InTheGame(Without).Contains(PluginName);
}

bool McpSendPluginReference(UEngineWireSubsystem* Self, const FString& RequestId,
                            McpSystemControlHandlers::FSystemControlSocket Socket, const IPlugin& Plugin,
                            const TArray<EBuildTargetType>& Targets, const McpSystemControlHandlers::FMcpBridgeSwitch& Bridges)
{
	bool bChanged = false;
	FString Error;
	if (!McpSystemControlHandlers::McpWritePluginReference(Plugin.GetName(), Targets, bChanged, Error))
	{
		Self->SendAutomationError(Socket, RequestId, Error, TEXT("PROJECT_SAVE_FAILED"));
		return true;
	}
	TArray<FString> Names;
	for (const EBuildTargetType Target : Targets)
	{
		Names.Add(LexToString(Target));
	}
	const bool bInEditor = Targets.Num() == 0 || Targets.Contains(EBuildTargetType::Editor);
	TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	Result->SetStringField(TEXT("pluginName"), Plugin.GetName());
	Result->SetBoolField(TEXT("enabled"), true);
	if (Names.Num() > 0)
	{
		Result->SetArrayField(TEXT("targets"), McpHandlerUtils::ToJsonStringArray(Names));
	}
	Result->SetBoolField(TEXT("changed"), bChanged || Bridges.Switched.Num() > 0);
	const FString BridgeNote = McpSystemControlHandlers::McpNoteBridges(*Result, Bridges);
	if (Names.Num() > 0 && !Targets.Contains(EBuildTargetType::Game) && McpAlwaysCooksContentOf(Plugin))
	{
		Result->SetArrayField(TEXT("warnings"), McpHandlerUtils::ToJsonStringArray({FString::Printf(
			TEXT("%s is in Project Settings > Packaging > Additional Asset Directories to Cook, so the next package fails "
				"on its assets: they need this plugin, which the game now leaves out. Add it to Directories to Never Cook "
				"(set_project_setting, section ProjectPackagingSettings, key DirectoriesToNeverCook): a plugin's own "
				"config can put it back on the first list."),
			*Plugin.GetMountedAssetPath())}));
	}
	// This editor loads plugins at startup only, so it changes only when its own target is added or dropped.
	Result->SetBoolField(TEXT("restartRequired"), Plugin.IsEnabled() != bInEditor || Bridges.Switched.Num() > 0);
	const FString Message = Names.Num() > 0
		? FString::Printf(TEXT("Plugin '%s' is %s enabled for %s targets only; a build for any other target%s leaves "
			"it out."), *Plugin.GetName(), bChanged ? TEXT("now") : TEXT("already"), *FString::Join(Names, TEXT(", ")),
			Targets.Contains(EBuildTargetType::Game) ? TEXT("") : TEXT(", a packaged game among them,"))
		: FString::Printf(TEXT("Plugin '%s' is %s enabled in the project file with no target allow-list."),
			*Plugin.GetName(), bChanged ? TEXT("now") : TEXT("already"));
	Self->SendAutomationResponse(Socket, RequestId, true, Message + BridgeNote, Result);
	return true;
}

TSharedPtr<FJsonObject> DescribePlugin(const TSharedRef<IPlugin>& Plugin)
{
	TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("name"), Plugin->GetName());
	McpSystemControlHandlers::McpDescribePluginState(*Plugin, *Entry);
	Entry->SetBoolField(TEXT("canContainContent"), Plugin->CanContainContent());
	const FPluginDescriptor& Descriptor = Plugin->GetDescriptor();
	Entry->SetStringField(TEXT("friendlyName"), Descriptor.FriendlyName);
	Entry->SetStringField(TEXT("category"), Descriptor.Category);
	Entry->SetStringField(TEXT("versionName"), Descriptor.VersionName);
	// Mounted content root, so a caller can immediately list assets the plugin
	// ships without guessing the /PluginName convention.
	Entry->SetStringField(TEXT("mountedContentPath"),
		Plugin->CanContainContent() ? Plugin->GetMountedAssetPath() : FString());
	return Entry;
}
} // namespace

namespace McpSystemControlHandlers {

bool HandleManagePlugins(UEngineWireSubsystem* Self,
                         const FString& RequestId, const FString& SubAction,
                         const TSharedPtr<FJsonObject>& Payload,
                         FSystemControlSocket RequestingSocket) {
  IPluginManager& PluginManager = IPluginManager::Get();

  if (SubAction == TEXT("list_plugins")) {
    FString Filter;
    Payload->TryGetStringField(TEXT("filter"), Filter);
    bool bEnabledOnly = false;
    Payload->TryGetBoolField(TEXT("enabledOnly"), bEnabledOnly);

    TArray<TSharedRef<IPlugin>> Discovered = PluginManager.GetDiscoveredPlugins();
    Discovered.Sort([](const TSharedRef<IPlugin>& A, const TSharedRef<IPlugin>& B) {
      return A->GetName() < B->GetName();
    });
    TArray<TSharedPtr<FJsonValue>> Plugins;
    for (const TSharedRef<IPlugin>& Plugin : Discovered) {
      if (bEnabledOnly && !Plugin->IsEnabled()) {
        continue;
      }
      const FPluginDescriptor& Descriptor = Plugin->GetDescriptor();
      if (!Filter.IsEmpty() && !Plugin->GetName().Contains(Filter) &&
          !Descriptor.FriendlyName.Contains(Filter) && !Descriptor.Category.Contains(Filter) &&
          !Descriptor.Description.Contains(Filter)) {
        continue;
      }
      Plugins.Add(MakeShared<FJsonValueObject>(DescribePlugin(Plugin)));
    }

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("plugins"), Plugins);
    Result->SetNumberField(TEXT("pluginCount"), Plugins.Num());
    Self->SendAutomationResponse(
        RequestingSocket, RequestId, true,
        FString::Printf(TEXT("Found %d plugin(s)."), Plugins.Num()), Result);
    return true;
  }

  const bool bEnable = SubAction == TEXT("enable_plugin");
  FString PluginName;
  if (!Payload->TryGetStringField(TEXT("pluginName"), PluginName) || PluginName.IsEmpty()) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              TEXT("Missing 'pluginName'."), TEXT("INVALID_ARGUMENT"));
    return true;
  }

  if (bEnable) {
    // A plugin folder put into the project while this editor runs is in no list yet: it, or a bridge, took a restart to be found.
    PluginManager.RefreshPluginsList();
  }
  TSharedPtr<IPlugin> Plugin = PluginManager.FindPlugin(PluginName);
  if (!Plugin.IsValid()) {
    Self->SendAutomationError(
        RequestingSocket, RequestId,
        FString::Printf(TEXT("Plugin '%s' is not installed. Use list_plugins to see available names."),
                        *PluginName),
        TEXT("NOT_FOUND"));
    return true;
  }
  // targets: the build targets the plugin is for, so ["Editor"] keeps an editor-only plugin out of a packaged game. Read
  // before anything is written (a bad one was refused as "nothing was written" after the bridges were switched).
  const TArray<TSharedPtr<FJsonValue>>* TargetValues = nullptr;
  const bool bTargets = bEnable && Payload->TryGetArrayField(TEXT("targets"), TargetValues) && TargetValues;
  TArray<EBuildTargetType> Targets;
  if (bTargets) {
    for (const TSharedPtr<FJsonValue>& Value : *TargetValues) {
      const FString Name = Value.IsValid() ? Value->AsString() : FString();
      EBuildTargetType Target = EBuildTargetType::Unknown;
      if (!LexTryParseString(Target, *Name)) {
        Self->SendAutomationError(RequestingSocket, RequestId,
                                  FString::Printf(TEXT("'%s' is not a build target: use Editor, Game, Client, Server "
                                                       "or Program. Nothing was written."), *Name),
                                  TEXT("INVALID_ARGUMENT"));
        return true;
      }
      Targets.AddUnique(Target);
    }
  }
  // A plugin that another loading plugin lists comes back at the next start, whatever the project file says. The packaged game
  // can still lose it: enable_plugin wrote it into the file for the game, and nothing took it back.
  const FString KeptOn = bEnable ? FString() : McpPluginKeptOnBy(Plugin->GetName());
  const bool bFromGame = !KeptOn.IsEmpty() && McpInGameByProjectAlone(Plugin->GetName());
  if (!KeptOn.IsEmpty() && !bFromGame) {
    Self->SendAutomationError(RequestingSocket, RequestId, KeptOn, TEXT("PLUGIN_STILL_NEEDED"));
    return true;
  }
  // EngineWire's bridge plugins go with the engine plugin they link (Public/McpActionPack.h).
  FString BridgeError;
  const FMcpBridgeSwitch Bridges = McpSwitchPluginBridges(Plugin->GetName(), bEnable, BridgeError);
  if (!BridgeError.IsEmpty()) {
    Self->SendAutomationError(RequestingSocket, RequestId, BridgeError, TEXT("PLUGIN_UPDATE_FAILED"));
    return true;
  }
  if (bTargets) {
    return McpSendPluginReference(Self, RequestId, RequestingSocket, *Plugin, Targets, Bridges);
  }
  // On only because another plugin needs it: the project file is what keeps it on once that plugin goes or is
  // limited to the editor, and it had said nothing. One the file turned off since this start, which nothing lists (the
  // engine drops the reference of a plugin off by default), is written back below.
  if (bEnable && Plugin->IsEnabled() && !Plugin->IsEnabledByDefault(true) && !McpProjectEnablesPlugin(PluginName) &&
      McpPluginOnForAnother(PluginName)) {
    return McpSendPluginReference(Self, RequestId, RequestingSocket, *Plugin, {}, Bridges);
  }
  // What the project file asks for is what the next start loads: a plugin enabled or disabled there since this start
  // still runs as it did, and is not yet what was asked.
  const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject();
  const FPluginReferenceDescriptor* Ref = Project ? Project->Plugins.FindByPredicate(
      [&PluginName](const FPluginReferenceDescriptor& Each) { return Each.Name == PluginName; }) : nullptr;
  const bool bNextStart = Ref ? Ref->bEnabled : Plugin->IsEnabledByDefault(true);
  // A hand-written reference without the plugin's platforms: brought up to date, as the editor's prompt asks at each start.
  bool bRefreshed = false;
  FString RefreshError;
  if (bEnable && !McpRefreshPluginReference(*Plugin, bRefreshed, RefreshError)) {
    Self->SendAutomationError(RequestingSocket, RequestId, RefreshError, TEXT("PROJECT_SAVE_FAILED"));
    return true;
  }
  if (bNextStart == bEnable) {
    const bool bPending = Plugin->IsEnabled() != bEnable;
    TSharedPtr<FJsonObject> NoOp = McpHandlerUtils::CreateResultObject();
    NoOp->SetStringField(TEXT("pluginName"), PluginName);
    NoOp->SetBoolField(TEXT("enabled"), bEnable);
    NoOp->SetBoolField(TEXT("changed"), Bridges.Switched.Num() > 0 || bRefreshed);
    NoOp->SetBoolField(TEXT("referenceUpdated"), bRefreshed);
    const FString BridgeNote = McpNoteBridges(*NoOp, Bridges);
    NoOp->SetBoolField(TEXT("restartRequired"), bPending || Bridges.Switched.Num() > 0);
    Self->SendAutomationResponse(
        RequestingSocket, RequestId, true,
        FString::Printf(TEXT("Plugin '%s' is already %s%s.%s%s"), *PluginName,
                        bEnable ? TEXT("enabled") : TEXT("disabled"),
                        bPending ? TEXT(" in the project file; restart the editor for it to take effect") : TEXT(""),
                        bRefreshed ? TEXT(" Its project file reference now carries the plugin's platforms.") : TEXT(""), *BridgeNote),
        NoOp);
    return true;
  }

  FText FailReason;
  if (!IProjectManager::Get().SetPluginEnabled(PluginName, bEnable, FailReason)) {
    Self->SendAutomationError(RequestingSocket, RequestId, FailReason.ToString(),
                              TEXT("PLUGIN_UPDATE_FAILED"));
    return true;
  }
  if (IProjectManager::Get().IsCurrentProjectDirty() &&
      !IProjectManager::Get().SaveCurrentProjectToDisk(FailReason)) {
    Self->SendAutomationError(RequestingSocket, RequestId, FailReason.ToString(),
                              TEXT("PROJECT_SAVE_FAILED"));
    return true;
  }

  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetStringField(TEXT("pluginName"), PluginName);
  Result->SetBoolField(TEXT("enabled"), bEnable);
  Result->SetBoolField(TEXT("changed"), true);
  const FString BridgeNote = McpNoteBridges(*Result, Bridges);
  // The .uproject is updated now, but module load/unload and content mounting only happen at startup, so a plugin
  // this editor runs otherwise waits on a restart. One the file had switched since this start is back to how it runs.
  const bool bRestart = !bFromGame && Plugin->IsEnabled() != bEnable;
  Result->SetBoolField(TEXT("restartRequired"), bRestart || Bridges.Switched.Num() > 0);
  Self->SendAutomationResponse(
      RequestingSocket, RequestId, true,
      FString::Printf(TEXT("Plugin '%s' %s in the project file%s.%s"), *PluginName,
                      bEnable ? TEXT("enabled") : TEXT("disabled"),
                      bRestart ? TEXT(". Restart the editor for it to take effect")
                      : bFromGame ? TEXT(": a packaged game goes without it. The editor keeps it on, as another plugin lists it")
                      : bEnable ? TEXT(", as this editor already runs it") : TEXT(", as this editor already runs without it"),
                      *BridgeNote),
      Result);
  return true;
}

}
