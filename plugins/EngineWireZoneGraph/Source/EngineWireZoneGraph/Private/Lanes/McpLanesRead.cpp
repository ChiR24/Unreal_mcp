// Copyright (c) 2025 EngineWire Contributors
//
// The world's built ZoneGraph lanes, read from every ZoneGraphData actor's storage into one graph, and whether the
// shapes changed since the last build: each data actor keeps the hash of the build settings and its level's shapes it was
// built from (FZoneGraphBuilder::CalculateCombinedShapeHash), made again here from the shapes as they are now.

#include "Lanes/McpLanes.h"

#if MCP_HAS_ZONEGRAPH // the engine plugin this file reads is linked (EngineWireZoneGraph.Build.cs)

#include "EngineUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "ZoneGraphData.h"
#include "ZoneGraphSettings.h"
#include "ZoneGraphSubsystem.h"
#include "ZoneShapeComponent.h"

namespace McpLanes
{
namespace
{
uint32 ShapeHash(const FZoneGraphBuilder& Builder, const ULevel* Level)
{
	uint32 Hash = GetDefault<UZoneGraphSettings>()->GetBuildHash();
	for (const FZoneGraphBuilderRegisteredComponent& Registered : Builder.GetRegisteredZoneShapeComponents())
	{
		if (Registered.Component && Registered.Component->GetComponentLevel() == Level)
		{
			Hash = HashCombine(Hash, Registered.Component->GetShapeHash());
		}
	}
	return Hash;
}
} // namespace

bool Read(UWorld* World, FGraph& Out, TArray<AActor*>& Stale, FString& Error)
{
	UZoneGraphSubsystem* Subsystem = World ? World->GetSubsystem<UZoneGraphSubsystem>() : nullptr;
	if (!Subsystem)
	{
		Error = TEXT("The level has no ZoneGraph subsystem.");
		return false;
	}
	TSet<ULevel*> Covered;
	for (TActorIterator<AZoneGraphData> It(World); It; ++It)
	{
		AZoneGraphData* Data = *It;
		// A restricted caller reads the lanes of the levels its paths hold only.
		if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Data))
		{
			continue;
		}
		Covered.Add(Data->GetLevel());
		// Shapes are editor only: in Play the lanes are what the level carries.
		if (!World->IsGameWorld() && ShapeHash(Subsystem->GetBuilder(), Data->GetLevel()) != Data->GetCombinedShapeHash())
		{
			Stale.Add(Data);
		}
		const FZoneGraphStorage& Storage = Data->GetStorage();
		const int32 Base = Out.Lanes.Num();
		const int32 ZoneBase = Out.Zones.Num();
		Out.Zones.AddDefaulted(Storage.Zones.Num());
		for (int32 Index = 0; Index < Storage.Lanes.Num(); ++Index)
		{
			const FZoneLaneData& Data0 = Storage.Lanes[Index];
			FLane& Lane = Out.Lanes.AddDefaulted_GetRef();
			Lane.Width = Data0.Width;
			Lane.Tags = Data0.Tags.GetValue();
			Lane.Zone = ZoneBase + Data0.ZoneIndex;
			Lane.Data = Data;
			for (int32 P = Data0.PointsBegin; P < Data0.PointsEnd; ++P)
			{
				Lane.Points.Add(Storage.LanePoints[P]);
			}
			for (int32 L = Data0.LinksBegin; L < Data0.LinksEnd; ++L)
			{
				const FZoneLaneLinkData& Link = Storage.LaneLinks[L];
				if (Link.Type == EZoneLaneLinkType::Outgoing)
				{
					Lane.Next.AddUnique(Base + Link.DestLaneIndex);
				}
				else if (Link.Type == EZoneLaneLinkType::Adjacent)
				{
					Lane.Adjacent.AddUnique(Base + Link.DestLaneIndex);
				}
			}
			Out.Zones[Lane.Zone].Add(Base + Index);
		}
	}
	// A shape in a level no data actor was built for: the builder makes one at the next build.
	for (const FZoneGraphBuilderRegisteredComponent& Registered : World->IsGameWorld() ? TArray<FZoneGraphBuilderRegisteredComponent>() : Subsystem->GetBuilder().GetRegisteredZoneShapeComponents())
	{
		if (Registered.Component && !Covered.Contains(Registered.Component->GetComponentLevel()) && Registered.Component->GetOwner())
		{
			Stale.AddUnique(Registered.Component->GetOwner());
		}
	}
	Out.Finish();
	if (Out.Lanes.IsEmpty() && Stale.IsEmpty())
	{
		Error = TEXT("The level has no ZoneGraph lanes: place Zone Shapes (or build_lane_graph from road splines) and build them.");
		return false;
	}
	return true;
}
} // namespace McpLanes

#endif // MCP_HAS_ZONEGRAPH
