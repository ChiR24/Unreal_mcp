// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

#include "USDIncludesStart.h"
#include "pxr/usd/usd/stage.h"
#include "USDIncludesEnd.h"

class AActor;
class UClass;
class USceneComponent;
class UWorld;

/**
 * The USD Stage actor (the USDImporter plugin's AUsdStageActor), reached through EngineWire's EngineWireUSDStage bridge
 * plugin, which links USDStage (EngineWire.uplugin does not list USDImporter, so EngineWire never turns it on).
 * EngineWireUSD's live checks and stage driving (open_usd_stage, sync_usd_stage, verify_usd on a stage actor) run on
 * these few calls; while the bridge is off they are refused with USD_STAGE_NOT_BUILT (enable_plugin USDImporter turns
 * both on). Game thread only.
 */
class IMcpUsdStageActor : public IModularFeature
{
public:
	static FName FeatureName() { return FName(TEXT("McpUsdStageActor")); }

	/** The registered bridge, or null where it is off. */
	static IMcpUsdStageActor* Get()
	{
		IModularFeatures& Features = IModularFeatures::Get();
		return Features.IsModularFeatureAvailable(FeatureName()) ? &Features.GetModularFeature<IMcpUsdStageActor>(FeatureName()) : nullptr;
	}

	virtual ~IMcpUsdStageActor() = default;

	/** AUsdStageActor. */
	virtual UClass* ActorClass() const = 0;
	/** The stage the actor shows, null when it has none open. Actor is a stage actor. */
	virtual pxr::UsdStageRefPtr Stage(const AActor& Actor) const = 0;
	/** The root layer's file as the actor keeps it (relative to the project folder when inside it), or empty. */
	virtual FString RootLayer(const AActor& Actor) const = 0;
	/** Opens the file as the actor's stage and loads its prims into the level. */
	virtual void SetRootLayer(AActor& Actor, const FString& Path) const = 0;
	/** The time code the actor shows its stage at. */
	virtual double Time(const AActor& Actor) const = 0;
	/** The component the actor made for the prim at PrimPath, or null. */
	virtual USceneComponent* GeneratedComponent(AActor& Actor, const FString& PrimPath) const = 0;
	/** The prim a generated component stands for (the mesh itself, or the parent it was collapsed into). */
	virtual FString SourcePrim(AActor& Actor, const USceneComponent* Component) const = 0;
};
