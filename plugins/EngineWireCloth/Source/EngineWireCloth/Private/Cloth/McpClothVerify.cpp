// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics verify_cloth_asset: the simulation mesh checks of a Chaos Cloth asset, changing nothing.

#include "Cloth/McpCloth.h"

#include "EngineWireSubsystem.h"

#if MCP_HAS_CLOTH_ASSET
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "ChaosCloth/ChaosClothingSimulationCloth.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothSimulationModel.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpCloth
{
namespace
{
int32 Root(TArray<int32>& Parent, int32 Index)
{
	while (Parent[Index] != Index)
	{
		Parent[Index] = Parent[Parent[Index]];
		Index = Parent[Index];
	}
	return Index;
}

// The solver's kinematic test (FClothingSimulationCloth): MaxDistance under 0.1 cm, or in the KinematicVertices3D set.
TArray<bool> Kinematic(const FChaosClothSimulationLodModel& Lod, const TSharedRef<const FManagedArrayCollection>* Collection, FVector2f& OutRange)
{
	using namespace Chaos::Softs;
	const int32 Count = Lod.Positions.Num();
	OutRange = FVector2f(0.f, 1.f);
	FString MapName = FPBDSphericalConstraint::MaxDistanceName.ToString(), SetName = TEXT("KinematicVertices3D");
	if (Collection)
	{
		const FCollectionPropertyConstFacade Properties{TSharedPtr<const FManagedArrayCollection>(*Collection)};
		OutRange = FPBDSphericalConstraint::GetWeightedFloatMaxDistance(Properties, FVector2f(0.f, 1.f));
		MapName = FPBDSphericalConstraint::GetMaxDistanceString(Properties, MapName);
		SetName = Chaos::FClothingSimulationCloth::GetKinematicVertices3DString(Properties, SetName);
	}
	const TArray<float>* Map = Lod.WeightMaps.Find(FName(MapName));
	const bool bMapped = Map && Map->Num() == Count && FMath::Abs(OutRange.Y - OutRange.X) > UE_KINDA_SMALL_NUMBER;
	const TSet<int32>* Set = Lod.VertexSets.Find(FName(SetName));
	TArray<bool> Out;
	Out.SetNumZeroed(Count);
	for (int32 Vertex = 0; Vertex < Count; ++Vertex)
	{
		const float MaxDistance = bMapped ? OutRange.X + (OutRange.Y - OutRange.X) * (*Map)[Vertex] : OutRange.X;
		Out[Vertex] = MaxDistance < MCP_CLOTH_KINEMATIC_DISTANCE_THRESHOLD || (Set && Set->Contains(Vertex));
	}
	return Out;
}
} // namespace

TSharedPtr<FJsonObject> Verify(const FString& Asset, const TArray<TSharedRef<const FManagedArrayCollection>>& Lods, const FChaosClothSimulationModel& Model, double MaxAspectRatio,
	bool bHasPhysicsAsset)
{
	using McpFindings::Finding;
	TArray<TSharedPtr<FJsonValue>> Problems, Notes, Rows;
	int32 Empty = 0, BadIndex = 0, NonFinite = 0, Degenerate = 0, Slivers = 0, Frozen = 0, Unpinned = 0, Unused = 0, Split = 0, Grows = 0;
	TArray<FString> EmptyAt, BadAt, DegenerateAt, SliverAt, FrozenAt, UnpinnedAt, UnusedAt, SplitAt, GrowsAt;
	for (int32 LodIndex = 0; LodIndex < Model.GetNumLods(); ++LodIndex)
	{
		const FChaosClothSimulationLodModel& Lod = Model.ClothSimulationLodModels[LodIndex];
		const int32 Count = Lod.Positions.Num();
		const int32 Triangles = Lod.Indices.Num() / 3;
		if (Triangles == 0)
		{
			++Empty;
			EmptyAt.Add(FString::Printf(TEXT("LOD %d"), LodIndex));
		}
		if (LodIndex > 0 && Count > Model.GetNumVertices(LodIndex - 1))
		{
			++Grows;
			GrowsAt.Add(FString::Printf(TEXT("LOD %d (%d vertices after %d)"), LodIndex, Count, Model.GetNumVertices(LodIndex - 1)));
		}
		for (const FVector3f& Position : Lod.Positions)
		{
			NonFinite += Position.ContainsNaN() ? 1 : 0;
		}
		TArray<bool> Used;
		Used.SetNumZeroed(Count);
		TArray<int32> Parent;
		Parent.SetNumUninitialized(Count);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Parent[Index] = Index;
		}
		double MinEdge = TNumericLimits<double>::Max(), MaxEdge = 0.0, WorstAspect = 0.0, Area = 0.0;
		for (int32 Triangle = 0; Triangle < Triangles; ++Triangle)
		{
			const int32 A = Lod.Indices[3 * Triangle], B = Lod.Indices[3 * Triangle + 1], C = Lod.Indices[3 * Triangle + 2];
			if (A < 0 || B < 0 || C < 0 || A >= Count || B >= Count || C >= Count || A == B || B == C || A == C) // unsigned in the asset: past 2^31 they read negative
			{
				++BadIndex;
				BadAt.Add(FString::Printf(TEXT("LOD %d triangle %d (%d %d %d)"), LodIndex, Triangle, A, B, C));
				continue;
			}
			Used[A] = Used[B] = Used[C] = true;
			Parent[Root(Parent, B)] = Root(Parent, A);
			Parent[Root(Parent, C)] = Root(Parent, A);
			const FVector PA(Lod.Positions[A]), PB(Lod.Positions[B]), PC(Lod.Positions[C]);
			const double Doubled = FVector::CrossProduct(PB - PA, PC - PA).Size();
			const double Longest = FMath::Max3(FVector::Dist(PA, PB), FVector::Dist(PB, PC), FVector::Dist(PC, PA));
			const double Shortest = FMath::Min3(FVector::Dist(PA, PB), FVector::Dist(PB, PC), FVector::Dist(PC, PA));
			MinEdge = FMath::Min(MinEdge, Shortest);
			MaxEdge = FMath::Max(MaxEdge, Longest);
			Area += 0.5 * Doubled;
			// Quality 1 for an equilateral triangle, 0 for a flat one; aspect ratio is the longest edge over the shortest altitude.
			const double Quality = Longest > 0.0 ? 2.0 * Doubled / (UE_SQRT_3 * Longest * Longest) : 0.0;
			if (!FMath::IsFinite(Doubled) || Quality < 1.0e-3)
			{
				++Degenerate;
				DegenerateAt.Add(FString::Printf(TEXT("LOD %d triangle %d"), LodIndex, Triangle));
				continue;
			}
			const double Aspect = Longest * Longest / Doubled;
			WorstAspect = FMath::Max(WorstAspect, Aspect);
			if (Aspect > MaxAspectRatio)
			{
				++Slivers;
				SliverAt.Add(FString::Printf(TEXT("LOD %d triangle %d (aspect ratio %.1f)"), LodIndex, Triangle, Aspect));
			}
		}
		TSet<int32> Islands;
		int32 LodUnused = 0;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (Used[Index])
			{
				Islands.Add(Root(Parent, Index));
			}
			else
			{
				++LodUnused;
				UnusedAt.Add(FString::Printf(TEXT("LOD %d vertex %d"), LodIndex, Index));
			}
		}
		Unused += LodUnused;
		if (Islands.Num() > 1)
		{
			++Split;
			SplitAt.Add(FString::Printf(TEXT("LOD %d (%d islands)"), LodIndex, Islands.Num()));
		}
		FVector2f Range;
		const TArray<bool> Held = Kinematic(Lod, Lods.IsValidIndex(LodIndex) ? &Lods[LodIndex] : nullptr, Range);
		const int32 Pinned = Held.FilterByPredicate([](bool Each) { return Each; }).Num();
		if (Count > 0 && Pinned == Count)
		{
			++Frozen;
			FrozenAt.Add(FString::Printf(TEXT("LOD %d (MaxDistance %.2f to %.2f cm)"), LodIndex, Range.X, Range.Y));
		}
		else if (Count > 0 && Pinned == 0)
		{
			++Unpinned;
			UnpinnedAt.Add(FString::Printf(TEXT("LOD %d"), LodIndex));
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("lod"), LodIndex);
		Row->SetNumberField(TEXT("vertices"), Count);
		Row->SetNumberField(TEXT("triangles"), Triangles);
		Row->SetNumberField(TEXT("kinematicVertices"), Pinned);
		Row->SetNumberField(TEXT("areaCm2"), McpFindings::Round(Area, 0.01));
		Row->SetNumberField(TEXT("minEdgeCm"), McpFindings::Round(Triangles ? MinEdge : 0.0, 0.01));
		Row->SetNumberField(TEXT("maxEdgeCm"), McpFindings::Round(MaxEdge, 0.01));
		Row->SetNumberField(TEXT("worstAspectRatio"), McpFindings::Round(WorstAspect, 0.01));
		Row->SetNumberField(TEXT("islands"), Islands.Num());
		int32 Tethers = 0;
		for (const TArray<TTuple<int32, int32, float>>& Batch : Lod.TetherData.Tethers)
		{
			Tethers += Batch.Num();
		}
		Row->SetNumberField(TEXT("tethers"), Tethers);
		TArray<FName> Maps;
		Lod.WeightMaps.GetKeys(Maps);
		TArray<TSharedPtr<FJsonValue>> MapNames;
		for (const FName& Map : Maps)
		{
			MapNames.Add(MakeShared<FJsonValueString>(Map.ToString()));
		}
		Row->SetArrayField(TEXT("weightMaps"), MapNames);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	McpFindings::Finding(Problems, TEXT("empty"), Model.GetNumLods() == 0 ? 1 : Empty, TEXT("No simulation mesh: the cloth has nothing to simulate."), EmptyAt);
	McpFindings::Finding(Problems, TEXT("bad_index"), BadIndex, TEXT("Triangles that name a missing vertex, or the same vertex twice."), BadAt);
	McpFindings::Finding(Problems, TEXT("non_finite"), NonFinite, TEXT("Vertices with a NaN or infinite position."));
	McpFindings::Finding(Problems, TEXT("degenerate"), Degenerate, TEXT("Triangles with no area: their springs have no rest shape."), DegenerateAt);
	McpFindings::Finding(Problems, TEXT("sliver"), Slivers, FString::Printf(TEXT("Triangles with an aspect ratio over %.1f: they stiffen the cloth and jitter."), MaxAspectRatio), SliverAt);
	McpFindings::Finding(Problems, TEXT("frozen"), Frozen, TEXT("Every vertex is kinematic (MaxDistance under 0.1 cm everywhere): the cloth does not move."), FrozenAt);
	McpFindings::Finding(Notes, TEXT("unpinned"), Unpinned, TEXT("No kinematic vertex: nothing holds the cloth to its component, so it falls away."), UnpinnedAt);
	McpFindings::Finding(Notes, TEXT("unused_vertices"), Unused, TEXT("Vertices no triangle uses."), UnusedAt);
	McpFindings::Finding(Notes, TEXT("islands"), Split, TEXT("Pieces of cloth that share no vertex."), SplitAt);
	McpFindings::Finding(Notes, TEXT("no_collision"), bHasPhysicsAsset ? 0 : 1, TEXT("No physics asset: the cloth collides with nothing of its wearer."));
	McpFindings::Finding(Notes, TEXT("lod_grows"), Grows, TEXT("LODs with more simulated vertices than the LOD before them."), GrowsAt);

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("asset"), Asset);
	Out->SetNumberField(TEXT("lods"), Model.GetNumLods());
	Out->SetArrayField(TEXT("rows"), Rows);
	return Out;
}

bool HandleVerifyClothAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Path = GetJsonStringField(Payload, TEXT("assetPath"));
	const UChaosClothAsset* Asset = Cast<UChaosClothAsset>(McpHandlerUtils::ResolveObjectFromPath(Path));
	const TSharedPtr<const FChaosClothSimulationModel> Model = Asset ? Asset->GetClothSimulationModel() : nullptr;
	if (!Model)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is not a cloth asset."), *Path), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	const TSharedPtr<FJsonObject> Result = Verify(Asset->GetPathName(), AsConst(*Asset).GetClothCollections(), *Model, FMath::Max(GetJsonNumberField(Payload, TEXT("maxAspectRatio"), 20.0), 1.2),
		Asset->GetPhysicsAsset() != nullptr);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d LODs; %s."), *Asset->GetPathName(), Model->GetNumLods(), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpCloth
#else
namespace McpCloth
{
static bool NotBuilt(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's ChaosClothAsset plugin lacks the API EngineWire's cloth bridge is written against (a cloth asset given its collections), so nothing of it was linked: use a newer engine."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}

bool HandleVerifyClothAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return NotBuilt(Bridge, RequestId, Socket); }
bool HandleMakeClothAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return NotBuilt(Bridge, RequestId, Socket); }
} // namespace McpCloth
#endif
