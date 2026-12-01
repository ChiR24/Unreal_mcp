// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

class FGeometryCollection;

/**
 * Voronoi cutting of a geometry collection's piece, offered by EngineWire's EngineWirePlanarCut bridge plugin, which
 * links the PlanarCut plugin (EngineWire.uplugin does not list it, so EngineWire never turns it on). The Physics pack's
 * make_destructible cuts through this where the bridge is on (enable_plugin PlanarCut turns it on) and keeps pieces
 * whole where it is not. Game thread only.
 */
class IMcpPlanarCut : public IModularFeature
{
public:
	static FName FeatureName() { return FName(TEXT("McpPlanarCut")); }

	virtual ~IMcpPlanarCut() = default;

	/**
	 * Cuts Bone of Collection into one cell per site: Sites and Bounds relative to Origin, the cells' origin in the
	 * collection's space. The new pieces are appended to the collection under Bone; returns how many were made.
	 */
	virtual int32 CutBone(FGeometryCollection& Collection, int32 Bone, const TArray<FVector>& Sites, const FBox& Bounds,
		const FVector& Origin, int32 Seed) = 0;

	/** The registered cutter, or null where the bridge is off. */
	static IMcpPlanarCut* Get()
	{
		IModularFeatures& Features = IModularFeatures::Get();
		return Features.IsModularFeatureAvailable(FeatureName()) ? &Features.GetModularFeature<IMcpPlanarCut>(FeatureName()) : nullptr;
	}
};
