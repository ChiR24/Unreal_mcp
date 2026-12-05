// Copyright (c) 2025 EngineWire Contributors
//
// make_destructible's cutting and gluing: Voronoi cells for each source piece (through the EngineWirePlanarCut bridge,
// where it is on: McpPlanarCutBridge.h), every cell
// hung straight from the root, then the engine's proximity with convex-hull contact areas stored as the connection
// graph.

#include "Destruction/McpDestruction.h"

#if MCP_HAS_DESTRUCTION
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionAlgo.h"
#include "GeometryCollection/GeometryCollectionClusteringUtility.h"
#include "GeometryCollection/GeometryCollectionProximityUtility.h"
#include "Math/RandomStream.h"
#include "McpPlanarCutBridge.h"

namespace McpDestruction
{
int32 Cut(FGeometryCollection& Collection, int32 Cells, double MinCm, int32 Seed)
{
	IMcpPlanarCut* const Cutter = IMcpPlanarCut::Get();
	if (Cells < 2 || !Cutter)
	{
		return 0;
	}
	TArray<int32> Sources;
	for (int32 Bone = 0; Bone < Collection.Transform.Num(); ++Bone)
	{
		if (Collection.Children[Bone].IsEmpty() && Collection.TransformToGeometryIndex[Bone] != INDEX_NONE)
		{
			Sources.Add(Bone);
		}
	}
	const TArray<FTransform> Global = GlobalTransforms(Collection);
	int32 Made = 0;
	for (const int32 Bone : Sources)
	{
		const FBox Bounds = Collection.BoundingBox[Collection.TransformToGeometryIndex[Bone]].TransformBy(Global[Bone]);
		if (Bounds.GetSize().GetMax() < MinCm)
		{
			continue;
		}
		FRandomStream Random(Seed + Bone);
		const FVector Origin = Bounds.GetCenter();
		TArray<FVector> Sites;
		for (int32 Site = 0; Site < Cells; ++Site)
		{
			Sites.Add(FVector(Random.FRandRange(Bounds.Min.X, Bounds.Max.X), Random.FRandRange(Bounds.Min.Y, Bounds.Max.Y), Random.FRandRange(Bounds.Min.Z, Bounds.Max.Z)) - Origin);
		}
		const int32 Before = Collection.Transform.Num();
		const FString Source = Collection.BoneName[Bone];
		Cutter->CutBone(Collection, Bone, Sites, Bounds.ShiftBy(-Origin), Origin, Seed);
		for (int32 New = Before, Count = 1; New < Collection.Transform.Num(); ++New)
		{
			Collection.BoneName[New] = FString::Printf(TEXT("%s_%d"), *Source, Count++);  // pieces named after their source
		}
		Made += Collection.Transform.Num() - Before;
	}
	// One level: every leaf moved under the root (keeping the names given above, which the clustering utility's own
	// move would rewrite from the parents'), the cut pieces' empty clusters dropped.
	for (int32 Bone = 0; Bone < Collection.Transform.Num(); ++Bone)
	{
		int32 Root = Collection.Parent[Bone];
		while (Root != INDEX_NONE && Collection.Parent[Root] != INDEX_NONE)
		{
			Root = Collection.Parent[Root];
		}
		if (Collection.Children[Bone].IsEmpty() && Root != INDEX_NONE && Collection.Parent[Bone] != Root)
		{
			GeometryCollectionAlgo::ParentTransforms(&Collection, Root, TArray<int32>{Bone});
		}
	}
	FGeometryCollectionClusteringUtility::RemoveDanglingClusters(&Collection);
	return Made;
}

void Glue(FGeometryCollection& Collection)
{
	FGeometryCollectionProximityPropertiesInterface::FProximityProperties Proximity = Collection.GetProximityProperties();
	Proximity.Method = EProximityMethod::ConvexHull;
	Proximity.DistanceThreshold = 1.0f;
	Proximity.ContactMethod = EProximityContactMethod::ConvexHullAreaContact;
	Proximity.RequireContactAmount = 2.0f;
	Proximity.ContactAreaMethod = EConnectionContactMethod::ConvexHullContactArea;
	Proximity.bUseAsConnectionGraph = true;
	Collection.SetProximityProperties(Proximity);
	FGeometryCollectionProximityUtility(&Collection).UpdateProximity();
}

void ClusterUnderNewRoot(FGeometryCollection& Collection, const FName RootName)
{
#if MCP_HAS_GC_CLUSTER_ROOT_NAME
	FGeometryCollectionClusteringUtility::ClusterAllBonesUnderNewRoot(&Collection, RootName, false);
#else
	// The older call names the new root ClusterBone and renames every bone under it after it: the names are put back.
	TArray<FString> Names;
	for (int32 Bone = 0; Bone < Collection.BoneName.Num(); ++Bone)
	{
		Names.Add(Collection.BoneName[Bone]);
	}
	FGeometryCollectionClusteringUtility::ClusterAllBonesUnderNewRoot(&Collection);
	for (int32 Bone = 0; Bone < Names.Num(); ++Bone)
	{
		Collection.BoneName[Bone] = Names[Bone];
	}
	Collection.BoneName[Names.Num()] = RootName.ToString();  // the root is the bone it appended
#endif
}
} // namespace McpDestruction
#endif
