// Copyright (c) 2025 EngineWire Contributors
//
// A geometry collection read as a structure (McpDestruction.h): its leaf pieces with their mass, the contacts between
// them and what holds them up. Contacts are computed on a copy with the engine's own proximity (the collection's
// proximity settings, contact areas from the convex hulls), so the asset is never changed by a reading.

#include "Destruction/McpDestruction.h"

#if MCP_HAS_DESTRUCTION
#include "Algo/Sort.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GeometryCollection/Facades/CollectionAnchoringFacade.h"
#include "GeometryCollection/Facades/CollectionConnectionGraphFacade.h"
#include "GeometryCollection/Facades/CollectionRemoveOnBreakFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionConvexUtility.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "GeometryCollection/GeometryCollectionProximityUtility.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#endif

namespace McpDestruction
{
#if MCP_HAS_DESTRUCTION
namespace
{
// What Chaos itself estimates a contact's area from when no area is stored: the overlap of the two boxes, its two
// largest sides.
double OverlapArea(const FBox& A, const FBox& B)
{
	const FBox Overlap = A.ExpandBy(1.0).Overlap(B.ExpandBy(1.0));
	if (!Overlap.IsValid)
	{
		return 0.0;
	}
	double Side[3] = {Overlap.GetSize().X, Overlap.GetSize().Y, Overlap.GetSize().Z};
	Algo::Sort(Side);
	return Side[1] * Side[2];
}

// A piece rests on the ground when a downward trace under its middle or under one of four inner points meets static
// geometry within GroundCm of its bottom.
bool OnGround(const UWorld& World, const FBox& Bounds, double GroundCm, const FCollisionQueryParams& Params)
{
	const FVector Size = Bounds.GetSize();
	const FVector Min = Bounds.Min;
	for (const FVector2D Fraction : {FVector2D(0.5, 0.5), FVector2D(0.25, 0.25), FVector2D(0.75, 0.25), FVector2D(0.25, 0.75), FVector2D(0.75, 0.75)})
	{
		const FVector Start(Min.X + Size.X * Fraction.X, Min.Y + Size.Y * Fraction.Y, Min.Z + 2.0);
		const FVector End(Start.X, Start.Y, Min.Z - GroundCm - 2.0);
		FHitResult Hit;
		if (World.LineTraceSingleByObjectType(Hit, Start, End, FCollisionObjectQueryParams(ECC_WorldStatic), Params)
			&& Hit.ImpactPoint.Z >= Min.Z - GroundCm - 0.5)
		{
			return true;
		}
	}
	return false;
}
} // namespace

#endif

#if MCP_HAS_DESTRUCTION
TArray<FTransform> GlobalTransforms(const FGeometryCollection& Collection)
{
	const int32 Num = Collection.Transform.Num();
	TArray<FTransform> Out;
	Out.SetNum(Num);
	TArray<bool> Done;
	Done.Init(false, Num);
	TArray<int32> Chain;
	for (int32 Bone = 0; Bone < Num; ++Bone)
	{
		for (int32 At = Bone; At != INDEX_NONE && !Done[At]; At = Collection.Parent[At])
		{
			Chain.Add(At);
		}
		while (Chain.Num())
		{
			const int32 At = Chain.Pop();
			const int32 Up = Collection.Parent[At];
			Out[At] = Up == INDEX_NONE ? FTransform(Collection.Transform[At]) : FTransform(Collection.Transform[At]) * Out[Up];
			Done[At] = true;
		}
	}
	return Out;
}
#endif

int32 FModel::Find(const FString& NameOrBone) const
{
	const int32 Index = Pieces.IndexOfByPredicate([&NameOrBone](const FPiece& Each) { return Each.Name.Equals(NameOrBone, ESearchCase::IgnoreCase); });
	if (Index != INDEX_NONE || !NameOrBone.IsNumeric())
	{
		return Index;
	}
	const int32 Bone = FCString::Atoi(*NameOrBone);
	return Pieces.IndexOfByPredicate([Bone](const FPiece& Each) { return Each.Bone == Bone; });
}

#if MCP_HAS_DESTRUCTION
bool Read(const UGeometryCollection& Asset, const UGeometryCollectionComponent* Component, double GroundCm, FModel& Out, FString& Error)
{
	const TSharedPtr<FGeometryCollection, ESPMode::ThreadSafe> Source = Asset.GetGeometryCollection();
	if (!Source.IsValid() || Source->Transform.Num() == 0)
	{
		Error = FString::Printf(TEXT("%s holds no geometry."), *Asset.GetPathName());
		return false;
	}
	Out = FModel();
	Out.Collection = Asset.GetPathName();
	Out.bPlaced = Component && Component->GetWorld();
	Out.Bones = Source->Transform.Num();
	Out.bClustering = Component ? Component->EnableClustering : Asset.EnableClustering;
	Out.DamageModel = (Component ? Component->DamageModel : Asset.DamageModel) == EDamageModelTypeEnum::Chaos_Damage_Model_UserDefined_Damage_Threshold ? TEXT("thresholds") : TEXT("material_strength");
	Out.Thresholds = Component ? Component->GetDamageThreshold() : Asset.DamageThreshold;
	Out.bRemoveOnSleep = Asset.bRemoveOnMaxSleep;
	const UPhysicalMaterial* Material = Component ? Component->BodyInstance.GetSimplePhysicalMaterial() : nullptr;
	Material = Material ? Material : Asset.PhysicsMaterial.Get();
	Material = Material ? Material : (GEngine ? GEngine->DefaultDestructiblePhysMaterial.Get() : nullptr);
	Out.TensileMPa = Material ? Material->Strength.TensileStrength : -1.0;
	const GeometryCollection::Facades::FCollectionConnectionGraphFacade Stored(*Source);
	Out.bStoredGraph = Stored.IsValid() && Stored.HasValidConnections();
	Out.StoredConnections = Out.bStoredGraph ? Stored.NumConnections() : 0;

	// The copy carries proximity and contact areas computed as the engine's fracture tools compute them.
	TUniquePtr<FGeometryCollection> Copy(Source->NewCopy<FGeometryCollection>());
	FGeometryCollectionProximityPropertiesInterface::FProximityProperties Proximity = Copy->GetProximityProperties();
	Proximity.bUseAsConnectionGraph = true;
	Proximity.ContactAreaMethod = EConnectionContactMethod::ConvexHullContactArea;
	Copy->SetProximityProperties(Proximity);
	FGeometryCollectionProximityUtility(Copy.Get()).UpdateProximity();
	FGeometryCollectionConvexUtility::SetVolumeAttributes(Copy.Get());
	const TManagedArray<float>& Volumes = Copy->GetAttribute<float>(TEXT("Volume"), FTransformCollection::TransformGroup);
	const TManagedArray<TSet<int32>>& Near = Copy->GetAttribute<TSet<int32>>(TEXT("Proximity"), FGeometryCollection::GeometryGroup);

	const TArray<FTransform> Global = GlobalTransforms(*Copy);
	const FTransform ToWorld = Component ? Component->GetComponentTransform() : FTransform::Identity;
	const double VolumeScale = FMath::Abs(ToWorld.GetScale3D().X * ToWorld.GetScale3D().Y * ToWorld.GetScale3D().Z);
	const Chaos::Facades::FCollectionAnchoringFacade Anchoring(*Copy);
	const bool bWholeAnchored = Component && (Component->ObjectType == EObjectStateTypeEnum::Chaos_Object_Kinematic || Component->ObjectType == EObjectStateTypeEnum::Chaos_Object_Static);
	const auto Anchored = [&](int32 Bone)
	{
		for (int32 At = Bone; At != INDEX_NONE; At = Copy->Parent[At])
		{
			const bool bFlag = Anchoring.HasAnchoredAttribute() && Anchoring.IsAnchored(At);
			const Chaos::EObjectStateType State = Anchoring.HasInitialDynamicStateAttribute() ? Anchoring.GetInitialDynamicState(At) : Chaos::EObjectStateType::Dynamic;
			if (bFlag || State == Chaos::EObjectStateType::Kinematic || State == Chaos::EObjectStateType::Static)
			{
				return true;
			}
		}
		return bWholeAnchored;
	};
	TArray<int32> PieceOfBone;
	PieceOfBone.Init(INDEX_NONE, Out.Bones);
	for (int32 Bone = 0; Bone < Out.Bones; ++Bone)
	{
		int32 Level = 0;
		for (int32 At = Copy->Parent[Bone]; At != INDEX_NONE; At = Copy->Parent[At])
		{
			++Level;
		}
		Out.Levels = FMath::Max(Out.Levels, Level + 1);
		if (Copy->Children[Bone].Num())
		{
			++Out.Clusters;
			continue;
		}
		const int32 Geometry = Copy->TransformToGeometryIndex[Bone];
		if (Geometry == INDEX_NONE || Copy->SimulationType[Bone] != FGeometryCollection::ESimulationTypes::FST_Rigid)
		{
			continue;
		}
		FPiece Piece;
		Piece.Bone = Bone;
		Piece.Name = Copy->BoneName[Bone];
		Piece.Volume = Volumes[Bone] * VolumeScale;
		Piece.Bounds = Copy->BoundingBox[Geometry].TransformBy(Global[Bone] * ToWorld);
		Piece.bAnchored = Anchored(Bone);
		PieceOfBone[Bone] = Out.Pieces.Add(Piece);
		Out.TotalVolume += Piece.Volume;
	}
	if (Out.Pieces.IsEmpty())
	{
		Error = FString::Printf(TEXT("%s has no rigid pieces with geometry."), *Asset.GetPathName());
		return false;
	}

	// Mass as the engine computes it: a density (the physical material's, or Mass as kg/m3) or Mass shared by volume.
#if MCP_HAS_GC_CACHED_MATERIAL_DENSITY
	const double MaterialDensity = Asset.CachedDensityFromPhysicsMaterialInGCm3;
#else
	const double MaterialDensity = Asset.PhysicsMaterial ? Asset.PhysicsMaterial->Density : 0.0;
#endif
	const double Density = Asset.bDensityFromPhysicsMaterial && Asset.PhysicsMaterial ? MaterialDensity / 1000.0
		: Asset.bMassAsDensity ? Asset.Mass / 1.0e6 : (Out.TotalVolume > 0.0 ? Asset.Mass / Out.TotalVolume : 0.0);
	for (FPiece& Piece : Out.Pieces)
	{
		Piece.Mass = FMath::Max<double>(Density * Piece.Volume, Asset.MinimumMassClamp);
		Out.TotalMass += Piece.Mass;
	}

	const GeometryCollection::Facades::FCollectionConnectionGraphFacade Graph(*Copy);
	TMap<TPair<int32, int32>, double> Areas;
	for (int32 Connection = 0; Graph.IsValid() && Graph.HasContactAreas() && Connection < Graph.NumConnections(); ++Connection)
	{
		const TPair<int32, int32> Bones = Graph.GetConnection(Connection);
		Areas.Add({FMath::Min(Bones.Key, Bones.Value), FMath::Max(Bones.Key, Bones.Value)}, Graph.GetConnectionContactArea(Connection));
	}
	for (int32 Geometry = 0; Geometry < Near.Num(); ++Geometry)
	{
		const int32 A = PieceOfBone[Copy->TransformIndex[Geometry]];
		for (const int32 Other : Near[Geometry])
		{
			const int32 B = PieceOfBone[Copy->TransformIndex[Other]];
			if (A != INDEX_NONE && B != INDEX_NONE && A < B)
			{
				const int32 BoneA = Out.Pieces[A].Bone, BoneB = Out.Pieces[B].Bone;
				const double* Area = Areas.Find({FMath::Min(BoneA, BoneB), FMath::Max(BoneA, BoneB)});
				Out.Contacts.Add({A, B});
				Out.ContactArea.Add(Area ? *Area : OverlapArea(Out.Pieces[A].Bounds, Out.Pieces[B].Bounds));
			}
		}
	}

	const GeometryCollection::Facades::FCollectionRemoveOnBreakFacade RemoveOnBreak(*Source);
	for (const FPiece& Piece : Out.Pieces)
	{
		Out.bRemoveOnBreak |= RemoveOnBreak.IsValid() && RemoveOnBreak.GetData(Piece.Bone).IsEnabled();
	}
	if (Out.bPlaced)
	{
		FCollisionQueryParams Params(TEXT("McpDestructionGround"), false, Component->GetOwner());
		for (FPiece& Piece : Out.Pieces)
		{
			Piece.bGround = OnGround(*Component->GetWorld(), Piece.Bounds, GroundCm, Params);
		}
	}
	return true;
}

#endif

McpSupportGraph::FGraph Graph(const FModel& Model, int32 Removed)
{
	McpSupportGraph::FGraph Out;
	for (int32 Index = 0; Index < Model.Pieces.Num(); ++Index)
	{
		const FPiece& Piece = Model.Pieces[Index];
		Out.Mass.Add(Index == Removed ? 0.0 : Piece.Mass);
		Out.Anchored.Add(Index != Removed && (Piece.bAnchored || Piece.bGround));
	}
	for (const TPair<int32, int32>& Contact : Model.Contacts)
	{
		if (Contact.Key != Removed && Contact.Value != Removed)
		{
			Out.Contacts.Add(Contact);
		}
	}
	return Out;
}
} // namespace McpDestruction
