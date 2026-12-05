// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to PlanarCut (EngineWirePlanarCut.Build.cs says why it is a plugin of its own): the Voronoi cutter
// make_destructible uses, offered as IMcpPlanarCut (EngineWire's Public/McpPlanarCutBridge.h).

#include "McpPlanarCutBridge.h"
#include "Modules/ModuleManager.h"

#if MCP_HAS_PLANAR_CUT
#include "GeometryCollection/GeometryCollection.h"
#include "PlanarCut.h"
#include "Voronoi/Voronoi.h"

namespace
{
class FMcpPlanarCutter final : public IMcpPlanarCut
{
public:
	virtual int32 CutBone(FGeometryCollection& Collection, int32 Bone, const TArray<FVector>& Sites, const FBox& Bounds,
		const FVector& Origin, int32 Seed) override
	{
		FVoronoiDiagram Voronoi(Sites, Bounds.ExpandBy(1.0), 0.1);
		FPlanarCells Planar(Sites, Voronoi);
		const int32 Before = Collection.Transform.Num();
		const int32 Bones[] = {Bone};
		CutMultipleWithPlanarCells(Planar, Collection, Bones, 0.0, 50.0, Seed, TOptional<FTransform>(FTransform::Identity), true, true, nullptr, Origin);
		return Collection.Transform.Num() - Before;
	}
};

FMcpPlanarCutter GCutter;
} // namespace
#endif

class FEngineWirePlanarCutModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if MCP_HAS_PLANAR_CUT
		IModularFeatures::Get().RegisterModularFeature(IMcpPlanarCut::FeatureName(), &GCutter);
#endif
	}

	virtual void ShutdownModule() override
	{
#if MCP_HAS_PLANAR_CUT
		IModularFeatures::Get().UnregisterModularFeature(IMcpPlanarCut::FeatureName(), &GCutter);
#endif
	}
};

IMPLEMENT_MODULE(FEngineWirePlanarCutModule, EngineWirePlanarCut)
