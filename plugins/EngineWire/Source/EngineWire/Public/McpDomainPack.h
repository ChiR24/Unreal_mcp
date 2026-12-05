// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

/**
 * A domain pack: handlers that need an optional engine plugin, built as a module of their own so the core module never
 * imports that plugin. Either a whole parent tool (EngineWirePCG links PCG and answers manage_pcg), or a set of actions
 * inside parent tools (the L3 packs such as EngineWireWorld add water and lane-graph actions to build_environment): a
 * pack registers once per tool it answers. The pack registers this feature from its StartupModule; EngineWire's
 * StartupModule loads it. A pack that links its engine plugin loads only where that plugin's module exists, as
 * EngineWireGameFeatures does; an L3 pack reaches its plugins by reflection, always loads, and refuses an action whose
 * plugin is off. Core keeps every parent tool's route: it asks the packs registered for the tool first (Claims), then the
 * tool's own handlers. Game thread only.
 */
class IMcpDomainPack : public IModularFeature
{
public:
	static FName FeatureName() { return FName(TEXT("McpDomainPack")); }

	virtual ~IMcpDomainPack() = default;

	/** The parent tool the pack answers (manage_pcg). */
	virtual FName ToolName() const = 0;

	/** Whether the pack answers this action of its tool; a pack that owns the whole tool claims every action. */
	virtual bool Claims(const FString& Action) const { return true; }

	/** Runs one action of that tool, as a built-in handler does: it answers through Subsystem and returns true. */
	virtual bool HandleAction(UEngineWireSubsystem& Subsystem, const FString& RequestId, const FString& Action,
		const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) = 0;

	/** The pack registered for Tool that claims Action (any action when Action is empty), or null. */
	static IMcpDomainPack* Find(FName Tool, const FString& Action = FString())
	{
		IModularFeatures& Features = IModularFeatures::Get();
		const int32 Count = Features.GetModularFeatureImplementationCount(FeatureName());
		for (int32 Index = 0; Index < Count; ++Index)
		{
			IMcpDomainPack* Pack = static_cast<IMcpDomainPack*>(Features.GetModularFeatureImplementation(FeatureName(), Index));
			if (Pack && Pack->ToolName() == Tool && (Action.IsEmpty() || Pack->Claims(Action)))
			{
				return Pack;
			}
		}
		return nullptr;
	}
};
