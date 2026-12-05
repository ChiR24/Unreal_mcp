// Copyright (c) 2025 EngineWire Contributors
//
// The OpenUSD reader and USD Stage driver (EngineWire/Public/McpUsdBridge.h), linked against the OpenUSD SDK; the USD
// Stage actor is reached through the EngineWireUSDStage bridge plugin (Public/McpUsdStageActor.h) where it is on. The
// World pack owns the manage_asset USD actions and asks this module for the work. This module is the EngineWireUSD bridge
// plugin's (EngineWireUSD.Build.cs says why it is a plugin of its own), loaded by it wherever it is on.

#include "Modules/ModuleManager.h"

#if MCP_HAS_USD
#include "McpUsdStageActor.h"
#include "Usd/McpUsdPxr.h"

namespace McpUsd
{
AActor* OpenStage(UWorld& World, const FString& Path, const FString& Label, const FVector& Location, bool& bSpawned, FString& Error);
bool Sync(AActor& StageActor, const FString& Direction, TArray<FString>& Pushed, TArray<FString>& Pulled, TArray<FString>& Left, FString& Error);
}

class FMcpUsdBridge final : public IMcpUsdBridge
{
public:
	virtual bool VerifyFile(const FString& Path, FMcpUsdReport& Out, FString& Error) override { return McpUsd::VerifyStage(Path, Out, Error); }
	virtual bool HasStageActor() const override { return IMcpUsdStageActor::Get() != nullptr; }
	virtual AActor* FindStageActor(const FString& Name) const override { return McpUsd::FindStageActor(Name); }
	virtual void VerifyLive(AActor& StageActor, FMcpUsdReport& Out) override
	{
		if (const pxr::UsdStageRefPtr Stage = McpUsd::LiveStage(StageActor))
		{
			McpUsd::VerifyOpened(Stage, {}, Out);
		}
		McpUsd::VerifyLive(StageActor, Out);
	}
	virtual AActor* OpenStage(UWorld& World, const FString& Path, const FString& Label, const FVector& Location, bool& bSpawned, FString& Error) override
	{
		return McpUsd::OpenStage(World, Path, Label, Location, bSpawned, Error);
	}
	virtual bool Sync(AActor& StageActor, const FString& Direction, TArray<FString>& Pushed, TArray<FString>& Pulled, TArray<FString>& Left, FString& Error) override
	{
		return McpUsd::Sync(StageActor, Direction, Pushed, Pulled, Left, Error);
	}
};
#endif

class FEngineWireUSDModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if MCP_HAS_USD
		IModularFeatures::Get().RegisterModularFeature(IMcpUsdBridge::FeatureName(), &Bridge);
#endif
	}

	virtual void ShutdownModule() override
	{
#if MCP_HAS_USD
		IModularFeatures::Get().UnregisterModularFeature(IMcpUsdBridge::FeatureName(), &Bridge);
#endif
	}

#if MCP_HAS_USD
private:
	FMcpUsdBridge Bridge;
#endif
};

IMPLEMENT_MODULE(FEngineWireUSDModule, EngineWireUSD)
