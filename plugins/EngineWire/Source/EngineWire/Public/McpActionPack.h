// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "EngineWireSubsystem.h"
#include "Interfaces/IPluginManager.h"
#include "McpDomainPack.h"

/**
 * The actions an L3 domain pack (EngineWireWorld, EngineWirePhysics...) adds to one parent tool, each with the engine
 * plugins it needs. An L3 pack reaches those plugins by reflection, so it links none of them and always loads; an action
 * whose plugin is off is refused here with <PLUGIN>_PLUGIN_NOT_ENABLED, and one whose plugin this engine version lacks
 * with <PLUGIN>_PLUGIN_NOT_IN_ENGINE, before its handler runs, so a handler
 * may assume its plugins' classes are loaded. A pack module owns one of these per parent tool and registers each.
 *
 * An action whose code must link its plugin (DMX, Live Link, Mutable...) lives in a bridge: a small plugin of its own
 * beside EngineWire (EngineWireDMX), off by default, that lists that plugin as its dependency, so a project that never
 * turns it on never gets the plugin, and EngineWire itself links nothing it does not list. The pack keeps the action's
 * entry with Bridge set and no handler: while the bridge is off it refuses with <BRIDGE>_NOT_BUILT (DMX_NOT_BUILT for
 * EngineWireDMX), and once the bridge is on it stops claiming the action, which the bridge's own pack answers.
 */
class FMcpActionPack final : public IMcpDomainPack
{
public:
	using FHandler = bool (*)(UEngineWireSubsystem& Subsystem, const FString& RequestId,
		const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);

	struct FAction
	{
		const TCHAR* Name;
		FHandler Handler;
		/** Engine plugins the action needs enabled (their names as Edit > Plugins lists them in the .uplugin). */
		TArray<const TCHAR*> Plugins;
		/** The bridge plugin whose pack answers the action (Handler is then null), or null. */
		const TCHAR* Bridge = nullptr;
	};

	FMcpActionPack(const TCHAR* InTool, TArray<FAction> InActions) : Tool(InTool), Actions(MoveTemp(InActions)) {}

	virtual FName ToolName() const override { return Tool; }

	virtual bool Claims(const FString& Action) const override
	{
		const FAction* Entry = FindAction(Action);
		return Entry && !(Entry->Bridge && IsPluginOn(Entry->Bridge));
	}

	virtual bool HandleAction(UEngineWireSubsystem& Subsystem, const FString& RequestId, const FString& Action,
		const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) override
	{
		const FAction* Entry = FindAction(Action);
		if (!Entry)
		{
			return false;
		}
		for (const TCHAR* Plugin : Entry->Plugins)
		{
			const TSharedPtr<IPlugin> Found = IPluginManager::Get().FindPlugin(Plugin);
			if (!Found.IsValid())
			{
				// Nothing to enable: the plugin came in a later engine version (or this install left it out).
				Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s needs the %s plugin, which this engine version does not have: it needs an engine that ships it."),
					Entry->Name, Plugin), FString::Printf(TEXT("%s_PLUGIN_NOT_IN_ENGINE"), *FString(Plugin).ToUpper()));
				return true;
			}
			if (!Found->IsEnabled())
			{
				Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s needs the %s plugin, which this project has turned off. Enable it (Edit > Plugins) and restart the editor."),
					Entry->Name, Plugin), FString::Printf(TEXT("%s_PLUGIN_NOT_ENABLED"), *FString(Plugin).ToUpper()));
				return true;
			}
		}
		if (Entry->Bridge)
		{
			// Claims answers no while the bridge is on, so the bridge is off (or missing) here.
			FString Stem(Entry->Bridge);
			Stem.RemoveFromStart(TEXT("EngineWire"));
			const bool bInstalled = IPluginManager::Get().FindPlugin(Entry->Bridge).IsValid();
			Subsystem.SendAutomationError(Socket, RequestId, bInstalled
				? FString::Printf(TEXT("%s runs in EngineWire's %s plugin, which links %s and is off in this project. enable_plugin %s turns it on "
					"together with %s; restart the editor after."), Entry->Name, Entry->Bridge, *FString::Join(Entry->Plugins, TEXT(", ")),
					Entry->Plugins.Num() > 0 ? Entry->Plugins[0] : Entry->Bridge, Entry->Bridge)
				: FString::Printf(TEXT("%s runs in EngineWire's %s plugin, which is not installed: copy its folder (plugins/%s) next to EngineWire's "
					"and enable it."), Entry->Name, Entry->Bridge, Entry->Bridge),
				Stem.ToUpper() + TEXT("_NOT_BUILT"));
			return true;
		}
		return Entry->Handler(Subsystem, RequestId, Payload, Socket);
	}

	/** Registers this pack (StartupModule) or takes it back (ShutdownModule). */
	void Register() { IModularFeatures::Get().RegisterModularFeature(IMcpDomainPack::FeatureName(), this); }
	void Unregister() { IModularFeatures::Get().UnregisterModularFeature(IMcpDomainPack::FeatureName(), this); }

private:
	static bool IsPluginOn(const TCHAR* Name)
	{
		const TSharedPtr<IPlugin> Found = IPluginManager::Get().FindPlugin(Name);
		return Found.IsValid() && Found->IsEnabled();
	}

	const FAction* FindAction(const FString& Action) const
	{
		return Actions.FindByPredicate([&Action](const FAction& Each) { return Action.Equals(Each.Name, ESearchCase::IgnoreCase); });
	}

	FName Tool;
	TArray<FAction> Actions;
};
