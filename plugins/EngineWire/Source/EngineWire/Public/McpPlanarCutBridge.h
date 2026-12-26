// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

class FGeometryCollection;

/**
 * Voronoi cutting for make_destructible. EngineWirePlanarCut registers the cutter only where Unreal has started
 * PlanarCut. Physics can still make whole pieces (cells 0 or 1) without a cutter. Game thread only.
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

	/** The registered cutter, or null when PlanarCut or its adapter is unavailable. */
	static ENGINEWIRE_API IMcpPlanarCut* Get();
};
