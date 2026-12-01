// Copyright (c) 2025 EngineWire Contributors
//
// The PCG domain pack: manage_pcg's handlers, which link the PCG plugin, behind IMcpDomainPack (EngineWire's
// Public/McpDomainPack.h). EngineWire's StartupModule loads this module only where the PCG module loads, so the core
// module carries no PCG import. Built against an engine or project without PCG it registers nothing, and the core route
// answers PCG_PLUGIN_NOT_AVAILABLE. It also registers the PCG family of the graph IR (Public/McpGraphIr.h).

#include "McpDomainPack.h"

#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"

#if MCP_HAS_PCG
#include "McpPCGPrivate.h"
#include "McpPCGGraphIr.h"

namespace
{
class FMcpPCGDomainPack final : public IMcpDomainPack
{
public:
	virtual FName ToolName() const override { return FName(TEXT("manage_pcg")); }

	virtual bool HandleAction(UEngineWireSubsystem& Subsystem, const FString& RequestId, const FString& Action,
		const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) override
	{
		return McpPCGHandlers::HandleManagePCGAction(Subsystem, RequestId, Action, Payload, Socket);
	}
};
} // namespace
#endif

class FEngineWirePCGModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if MCP_HAS_PCG
		IModularFeatures::Get().RegisterModularFeature(IMcpDomainPack::FeatureName(), &Pack);
		IModularFeatures::Get().RegisterModularFeature(IMcpGraphIrAdapter::FeatureName(), &GraphIr);
#endif
	}

	virtual void ShutdownModule() override
	{
#if MCP_HAS_PCG
		IModularFeatures::Get().UnregisterModularFeature(IMcpDomainPack::FeatureName(), &Pack);
		IModularFeatures::Get().UnregisterModularFeature(IMcpGraphIrAdapter::FeatureName(), &GraphIr);
#endif
	}

private:
#if MCP_HAS_PCG
	FMcpPCGDomainPack Pack;
	FMcpPCGGraphIrAdapter GraphIr;
#endif
};

IMPLEMENT_MODULE(FEngineWirePCGModule, EngineWirePCG)
