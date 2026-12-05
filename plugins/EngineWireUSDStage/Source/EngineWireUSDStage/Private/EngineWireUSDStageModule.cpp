// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to the USD Stage actor (EngineWireUSDStage.Build.cs says why it is a plugin of its own), offered
// as IMcpUsdStageActor (EngineWireUSD's Public/McpUsdStageActor.h): the few calls EngineWireUSD's live checks and stage
// driving need from AUsdStageActor.

#include "Modules/ModuleManager.h"

#if MCP_HAS_USD_STAGE
#include "Components/SceneComponent.h"
#include "McpUsdStageActor.h"
#include "USDStageActor.h"

namespace
{
class FMcpUsdStageActor final : public IMcpUsdStageActor
{
public:
	virtual UClass* ActorClass() const override { return AUsdStageActor::StaticClass(); }
	virtual pxr::UsdStageRefPtr Stage(const AActor& Actor) const override { return pxr::UsdStageRefPtr(CastChecked<AUsdStageActor>(&Actor)->GetUsdStage()); }
	virtual FString RootLayer(const AActor& Actor) const override { return CastChecked<AUsdStageActor>(&Actor)->RootLayer.FilePath; }
	virtual void SetRootLayer(AActor& Actor, const FString& Path) const override { CastChecked<AUsdStageActor>(&Actor)->SetRootLayer(Path); }
	virtual double Time(const AActor& Actor) const override { return CastChecked<AUsdStageActor>(&Actor)->GetTime(); }
	virtual USceneComponent* GeneratedComponent(AActor& Actor, const FString& PrimPath) const override
	{
		return CastChecked<AUsdStageActor>(&Actor)->GetGeneratedComponent(PrimPath);
	}
	virtual FString SourcePrim(AActor& Actor, const USceneComponent* Component) const override
	{
		return CastChecked<AUsdStageActor>(&Actor)->GetSourcePrimPath(Component);
	}
};

FMcpUsdStageActor GStageActor;
} // namespace
#endif

class FEngineWireUSDStageModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if MCP_HAS_USD_STAGE
		IModularFeatures::Get().RegisterModularFeature(IMcpUsdStageActor::FeatureName(), &GStageActor);
#endif
	}

	virtual void ShutdownModule() override
	{
#if MCP_HAS_USD_STAGE
		IModularFeatures::Get().UnregisterModularFeature(IMcpUsdStageActor::FeatureName(), &GStageActor);
#endif
	}
};

IMPLEMENT_MODULE(FEngineWireUSDStageModule, EngineWireUSDStage)
