// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics make_destructible: static mesh actors that form a structure (walls, columns, a deck) become one
// geometry collection that stands and collapses as a structure. Each source mesh is a piece, cut into Voronoi cells
// where the EngineWirePlanarCut bridge is on; every piece hangs straight from the root, so the contacts between pieces are the glue.
// The engine's proximity, with contact areas from the convex hulls, is stored as the connection graph Chaos simulates,
// so the strain a piece takes is shared by the area it touches its neighbours with (the material strength damage
// model); the pieces that rest on the ground are anchored, and broken pieces are removed after a while. One undo step;
// the asset is saved; then verify_destruction runs on the new actor and is the answer.

#include "Destruction/McpDestruction.h"

#include "EngineWireSubsystem.h"
#include "McpPlanarCutBridge.h"

#if MCP_HAS_DESTRUCTION
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GeometryCollection/Facades/CollectionAnchoringFacade.h"
#include "GeometryCollection/Facades/CollectionRemoveOnBreakFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionActor.h"
#include "GeometryCollection/GeometryCollectionClusteringUtility.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionEngineConversion.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "GeometryCollection/GeometryCollectionUtility.h"
#include "Misc/PackageName.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "ScopedTransaction.h"

namespace McpDestruction
{
bool HandleMakeDestructible(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World || GEditor->PlayWorld)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Stop Play first: the structure is made in the editor level."), TEXT("PIE_ACTIVE"));
		return true;
	}
	TArray<AActor*> Sources;
	TArray<UStaticMeshComponent*> Meshes;
	for (const FString& Name : McpGetStringListField(Payload, TEXT("actorNames"), TEXT("actorName")))
	{
		AActor* Actor = FindActorByNameInWorldForMcp(World, Name, false);
		if (!Actor)
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor '%s' in the level."), *Name), TEXT("NOT_FOUND"));
			return true;
		}
		TArray<UStaticMeshComponent*> Found;
		Actor->GetComponents(Found);
		Found.RemoveAll([](const UStaticMeshComponent* Each) { return !Each->GetStaticMesh(); });
		if (Found.IsEmpty())
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' has no static mesh to break."), *Name), TEXT("NOT_A_STATIC_MESH"));
			return true;
		}
		Sources.AddUnique(Actor);
		Meshes.Append(Found);
	}
	if (Sources.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Name the static mesh actors the structure is made of (actorNames)."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const FString MaterialPath = GetJsonStringField(Payload, TEXT("physicsMaterial"));
	UPhysicalMaterial* Material = MaterialPath.IsEmpty() ? nullptr : Cast<UPhysicalMaterial>(McpHandlerUtils::ResolveObjectFromPath(MaterialPath));
	if (!MaterialPath.IsEmpty() && !Material)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is not a physical material."), *MaterialPath), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	const FString Anchor = GetJsonStringField(Payload, TEXT("anchor"), TEXT("ground"));
	const FString DamageModel = GetJsonStringField(Payload, TEXT("damageModel"), TEXT("material_strength"));
	if ((Anchor != TEXT("ground") && Anchor != TEXT("none")) || (DamageModel != TEXT("material_strength") && DamageModel != TEXT("thresholds")))
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("anchor is ground or none; damageModel is material_strength or thresholds."), TEXT("INVALID_ARGUMENT"));
		return true;
	}

	FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "MakeDestructible", "Make Destructible"));
	const FTransform Reference(Sources[0]->GetActorRotation(), Sources[0]->GetActorLocation());
	FString PackageName = GetJsonStringField(Payload, TEXT("path"), TEXT("/Game/Destruction")) / GetJsonStringField(Payload, TEXT("name"), TEXT("GC_") + Sources[0]->GetActorLabel());
	FString AssetName = FPackageName::GetShortName(PackageName);
	if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName))
	{
		// Taken: the asset tools' next free name (a trailing number counts up).
		FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().CreateUniqueAssetName(PackageName, TEXT(""), PackageName, AssetName);
	}
	UGeometryCollection* Asset = NewObject<UGeometryCollection>(CreatePackage(*PackageName), FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional);
	const TSharedPtr<FGeometryCollection, ESPMode::ThreadSafe> Collection = Asset->GetGeometryCollection();
	TArray<FString> Labels;
	for (const UStaticMeshComponent* Mesh : Meshes)
	{
		const FTransform Local = Mesh->GetComponentTransform().GetRelativeTransform(Reference);
		const TArray<UMaterialInterface*> Materials = Mesh->GetMaterials();
		Asset->GeometrySource.Emplace(FSoftObjectPath(Mesh->GetStaticMesh()), Local, TArray<TObjectPtr<UMaterialInterface>>(Materials), false, false);
		const int32 First = Collection->Transform.Num();
		FGeometryCollectionEngineConversion::AppendStaticMesh(Mesh->GetStaticMesh(), Materials, Local, Asset, false, false, false, false);
		for (int32 Bone = First; Bone < Collection->Transform.Num(); ++Bone)
		{
			Collection->BoneName[Bone] = Mesh->GetOwner()->GetActorLabel();
		}
	}
	Asset->InitializeMaterials(false);
	if (FGeometryCollectionClusteringUtility::ContainsMultipleRootBones(Collection.Get()))
	{
		ClusterUnderNewRoot(*Collection, FName(*AssetName));
	}
	const int32 CellsMade = Cut(*Collection, FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("cells"), 8)), 0, 64),
		FMath::Max(GetJsonNumberField(Payload, TEXT("minPieceCm"), 40.0), 1.0), static_cast<int32>(GetJsonNumberField(Payload, TEXT("seed"), 1)));
	FGeometryCollectionClusteringUtility::UpdateHierarchyLevelOfChildren(Collection.Get(), Asset->GetRootIndex() == INDEX_NONE ? 0 : Asset->GetRootIndex());
	Asset->UpdateConvexGeometry();
	Glue(*Collection);
	Asset->EnableClustering = true;
	Asset->DamageModel = DamageModel == TEXT("thresholds") ? EDamageModelTypeEnum::Chaos_Damage_Model_UserDefined_Damage_Threshold
		: EDamageModelTypeEnum::Chaos_Damage_Model_Material_Strength_And_Connectivity_DamageThreshold;
	const TArray<TSharedPtr<FJsonValue>>* Thresholds = nullptr;
	if (Payload->TryGetArrayField(TEXT("damageThresholds"), Thresholds) && Thresholds->Num())
	{
		Asset->DamageThreshold.Reset();
		for (const TSharedPtr<FJsonValue>& Each : *Thresholds)
		{
			Asset->DamageThreshold.Add(static_cast<float>(Each->AsNumber()));
		}
	}
	if (Material)
	{
		Asset->PhysicsMaterial = Material;
		Asset->bDensityFromPhysicsMaterial = true;
	}
	TArray<int32> Leaves;
	for (int32 Bone = 0; Bone < Collection->Transform.Num(); ++Bone)
	{
		if (Collection->Children[Bone].IsEmpty())
		{
			Leaves.Add(Bone);
		}
	}
	const double RemoveAfter = FMath::Clamp(GetJsonNumberField(Payload, TEXT("removeDebrisSeconds"), 10.0), 0.0, 600.0);
	if (RemoveAfter > 0.0)
	{
		GeometryCollection::Facades::FCollectionRemoveOnBreakFacade RemoveOnBreak(*Collection);
		RemoveOnBreak.DefineSchema();
		RemoveOnBreak.SetFromIndexArray(Leaves, GeometryCollection::Facades::FRemoveOnBreakData(true, FVector2f(RemoveAfter, RemoveAfter * 1.5f), false, FVector2f(1.0f, 2.0f)));
	}

	// The sources go first, so the ground probe below meets only the ground.
	const bool bKeep = GetJsonBoolField(Payload, TEXT("keepSources"), false);
	for (AActor* Actor : Sources)
	{
		Actor->Modify();
		if (bKeep)
		{
			Actor->SetActorHiddenInGame(true);
			Actor->SetIsTemporarilyHiddenInEditor(true);
			Actor->SetActorEnableCollision(false);
		}
		else
		{
			World->EditorDestroyActor(Actor, true);
		}
	}
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AGeometryCollectionActor* Actor = World->SpawnActor<AGeometryCollectionActor>(AGeometryCollectionActor::StaticClass(), Reference, Spawn);
	Actor->SetFlags(RF_Transactional);
	Actor->SetActorLabel(AssetName);
	UGeometryCollectionComponent* Component = Actor->GetGeometryCollectionComponent();
	Asset->InvalidateCollection();
	Asset->RebuildRenderData();
	::GeometryCollection::GenerateTemporaryGuids(Collection.Get(), 0, true);
	Component->SetRestCollection(Asset);
	if (!Material && GEngine)
	{
		Component->SetPhysMaterialOverride(GEngine->DefaultDestructiblePhysMaterial);
	}

	FModel Model;
	FString Error;
	const double GroundCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("groundCm"), 5.0), 0.0, 200.0);
	int32 AnchoredCount = 0;
	if (Anchor == TEXT("ground") && Read(*Asset, Component, GroundCm, Model, Error))
	{
		Chaos::Facades::FCollectionAnchoringFacade Anchoring(*Collection);
		Anchoring.AddAnchoredAttribute();
		for (const FPiece& Piece : Model.Pieces)
		{
			Anchoring.SetAnchored(Piece.Bone, Piece.bGround);
			AnchoredCount += Piece.bGround ? 1 : 0;
		}
		Asset->InvalidateCollection();
		Component->SetRestCollection(Asset);
	}
	FAssetRegistryModule::AssetCreated(Asset);
	Asset->MarkPackageDirty();
	Asset->PostEditChange();
#if MCP_HAS_GC_CACHE_MATERIAL_DENSITY
	// The density the asset keeps from its physical material is cached now, as the save would cache it: filled only while
	// saving, the property's name was missing from the package's name map and 5.4 refused the save
	// ("Name CachedDensityFromPhysicsMaterialInGCm3 is not mapped").
	Asset->CacheMaterialDensity();
#endif
	const bool bSaved = UEditorAssetLibrary::SaveLoadedAsset(Asset, false);
	if (!Read(*Asset, Component, GroundCm, Model, Error))
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("NOT_A_GEOMETRY_COLLECTION"));
		return true;
	}
	const TSharedPtr<FJsonObject> Result = Verify(Model, 10);
	Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
	Result->SetStringField(TEXT("collectionPath"), Asset->GetPathName());
	Result->SetNumberField(TEXT("sourcePieces"), Meshes.Num());
	Result->SetNumberField(TEXT("cellsMade"), CellsMade);
	Result->SetNumberField(TEXT("anchored"), AnchoredCount);
	Result->SetBoolField(TEXT("sourcesKept"), bKeep);
	Result->SetBoolField(TEXT("saved"), bSaved);
	Result->SetBoolField(TEXT("cutAvailable"), IMcpPlanarCut::Get() != nullptr);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s made from %d meshes: %d pieces, %d anchored on the ground; %s."), *Asset->GetPathName(), Meshes.Num(),
		Model.Pieces.Num(), AnchoredCount, *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpDestruction
#else
namespace McpDestruction
{
bool HandleMakeDestructible(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's geometry collections have no anchoring and connection graph facades to build a structure with."), TEXT("DESTRUCTION_NOT_BUILT"));
	return true;
}
} // namespace McpDestruction
#endif
