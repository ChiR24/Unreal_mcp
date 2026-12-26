// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "EngineWireSubsystem.h"
#include "Interfaces/IPluginManager.h"
#include "McpDomainPack.h"

/**
 * A pack adds actions to one parent tool. Each handler runs only where its engine plugins are enabled.
 * For actions implemented by an optional module, the always-loaded pack keeps a fallback with no handler.
 * The registered implementation wins; a missing implementation still gives a specific refusal.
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
		/** A fallback names the module providing the handler, in a sibling plugin or inside EngineWire. */
		const TCHAR* Bridge = nullptr;
	};

	FMcpActionPack(const TCHAR* InTool, TArray<FAction> InActions) : Tool(InTool), Actions(MoveTemp(InActions)) {}

	virtual FName ToolName() const override { return Tool; }

	virtual bool Claims(const FString& Action) const override
	{
		const FAction* Entry = FindAction(Action);
		return Entry && (Entry->Handler || (Entry->Bridge && !MissingAdapter(Tool.ToString().ToLower() + TEXT(".") + Entry->Name).IsEmpty()));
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
			FString Stem(Entry->Bridge);
			Stem.RemoveFromStart(TEXT("EngineWire"));
			const FString Code = Stem.ToUpper() + TEXT("_NOT_BUILT");
			if (IsInternal(Entry->Bridge))
			{
				Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s needs the internal %s module. Check that %s loaded at startup and that this build supports it."),
					Entry->Name, Entry->Bridge, *FString::Join(Entry->Plugins, TEXT(", "))), Code);
				return true;
			}
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Entry->Bridge);
			if (Plugin && Plugin->IsEnabled())
			{
				Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is enabled but did not register %s. Check this build's plugin support."), Entry->Bridge, Entry->Name), Code);
				return true;
			}
			Subsystem.SendAutomationError(Socket, RequestId, Plugin.IsValid()
				? FString::Printf(TEXT("%s runs in EngineWire's %s plugin, which links %s and is off in this project. enable_plugin %s turns it on "
					"together with %s; restart the editor after."), Entry->Name, Entry->Bridge, *FString::Join(Entry->Plugins, TEXT(", ")),
					Entry->Plugins.Num() > 0 ? Entry->Plugins[0] : Entry->Bridge, Entry->Bridge)
				: FString::Printf(TEXT("%s runs in EngineWire's %s plugin, which is not installed: copy its folder (plugins/%s) next to EngineWire's "
					"and enable it."), Entry->Name, Entry->Bridge, Entry->Bridge), Code);
			return true;
		}
		return Entry->Handler(Subsystem, RequestId, Payload, Socket);
	}

	void Register() { SetRegistered(true); }
	void Unregister() { SetRegistered(false); }

	/** Name of a provider for which only the fallback is registered. Safe on discovery threads. */
	static ENGINEWIRE_API FString MissingAdapter(const FString& Id);

private:
	static ENGINEWIRE_API bool IsInternal(const TCHAR* ModuleName);
	ENGINEWIRE_API void SetRegistered(bool bRegister);

	const FAction* FindAction(const FString& Action) const
	{
		return Actions.FindByPredicate([&Action](const FAction& Each) { return Action.Equals(Each.Name, ESearchCase::IgnoreCase); });
	}

	FName Tool;
	TArray<FAction> Actions;
};
