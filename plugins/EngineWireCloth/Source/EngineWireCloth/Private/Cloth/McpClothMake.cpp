// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics make_cloth_asset: a Chaos Cloth asset from a static mesh, or a panel in the XZ plane sizeCm
// across with resolution quads along each side. The engine's cloth tools build it: the sim mesh welded on position, the
// same mesh rendered, the engine's default cloth config, a MaxDistance map that pins the top of the cloth (a curtain)
// or its left side (a flag), and long range tethers from the pinned vertices. The asset is built and saved, optionally placed on an actor
// (record_sim_cache can then record it), and verify_cloth_asset's checks answer.

#include "Cloth/McpCloth.h"

#include "EngineWireSubsystem.h"

#if MCP_HAS_CLOTH_ASSET
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "ChaosCloth/ChaosClothConfig.h"
#include "ChaosCloth/ChaosClothingSimulationConfig.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothComponent.h"
#include "ChaosClothAsset/ClothEngineTools.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ChaosClothAsset/ClothSimulationModel.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Generators/RectangleMeshGenerator.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "Safety/McpSafeOperations.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

namespace McpCloth
{
int32 PinWeights(TConstArrayView<FVector3f> Positions, double PinPercent, bool bPinLeft, TArray<float>& OutWeights)
{
	const auto Along = [bPinLeft](const FVector3f& Position) { return bPinLeft ? -Position.X : Position.Z; };
	float Low = TNumericLimits<float>::Max(), High = -TNumericLimits<float>::Max();
	for (const FVector3f& Position : Positions)
	{
		Low = FMath::Min(Low, Along(Position));
		High = FMath::Max(High, Along(Position));
	}
	const float Cut = High - (High - Low) * static_cast<float>(PinPercent / 100.0);
	int32 Pinned = 0;
	OutWeights.SetNumUninitialized(Positions.Num());
	for (int32 Vertex = 0; Vertex < Positions.Num(); ++Vertex)
	{
		const bool bPinned = PinPercent > 0.0 && Along(Positions[Vertex]) >= Cut - UE_KINDA_SMALL_NUMBER;
		OutWeights[Vertex] = bPinned ? 0.f : 1.f;
		Pinned += bPinned ? 1 : 0;
	}
	return Pinned;
}

AActor* PlaceCloth(UWorld& World, UChaosClothAsset& Asset, const FString& ActorName, const FVector& Location)
{
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(World.GetCurrentLevel(), AActor::StaticClass(), FName(*ActorName));
	AActor* Actor = World.SpawnActor<AActor>(Location, FRotator::ZeroRotator, Params);
	UChaosClothComponent* Component = Actor ? NewObject<UChaosClothComponent>(Actor, TEXT("Cloth"), RF_Transactional) : nullptr;
	if (!Component)
	{
		return nullptr;
	}
	Component->SetWorldLocation(Actor->GetActorLocation());
	Actor->SetRootComponent(Component);
	Actor->AddInstanceComponent(Component);
	Component->SetAsset(&Asset);
	Component->RegisterComponent();
	Actor->SetActorLabel(ActorName);
	return Actor;
}

TSharedRef<FManagedArrayCollection> MakeCollection(const UE::Geometry::FDynamicMesh3& Surface, const FString& MaterialPath, double PinPercent, bool bPinLeft, double MaxDistanceCm, int32& OutPinned)
{
	using namespace UE::Chaos::ClothAsset;
	using namespace Chaos::Softs;
	const TSharedRef<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
	FCollectionClothFacade Cloth(Collection);
	Cloth.DefineSchema();
	FClothGeometryTools::BuildSimMeshFromDynamicMesh(Collection, Surface, 0, FVector2f(1.f), false);
	FClothGeometryTools::CopySimMeshToRenderMesh(Collection, FSoftObjectPath(MaterialPath), true);
	FClothGeometryTools::BindMeshToRootBone(Collection, true, true);  // no source skeleton: both meshes follow the root

	// The engine's default cloth config, as the Simulation Default Config node writes it.
	Chaos::FClothingSimulationConfig Config;
	Config.Initialize(GetDefault<UChaosClothConfig>(), GetDefault<UChaosClothSharedSimConfig>());
	Config.GetPropertyCollection(0)->CopyTo(&Collection.Get());
	FCollectionPropertyMutableFacade Properties(Collection);
	Properties.SetWeightedFloatValue(FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f, static_cast<float>(MaxDistanceCm)));
	Properties.SetStringValue(FPBDSphericalConstraint::MaxDistanceName, FPBDSphericalConstraint::MaxDistanceName.ToString());

	// MaxDistance 0 (kinematic) for the pinned vertices, the whole range elsewhere.
	Cloth.AddWeightMap(FPBDSphericalConstraint::MaxDistanceName);
	TArray<float> Weights;
	OutPinned = PinWeights(Cloth.GetSimPosition3D(), PinPercent, bPinLeft, Weights);
	const TArrayView<float> MaxDistance = Cloth.GetWeightMap(FPBDSphericalConstraint::MaxDistanceName);
	for (int32 Vertex = 0; Vertex < Weights.Num(); ++Vertex)
	{
		MaxDistance[Vertex] = Weights[Vertex];
	}
	FClothEngineTools::GenerateTethers(Collection, FPBDSphericalConstraint::MaxDistanceName, true, FVector2f(0.f, static_cast<float>(MaxDistanceCm)));
	return Collection;
}

bool HandleMakeClothAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	const McpHandlerUtils::FEditorEdit Edit = McpHandlerUtils::EditorEdit(!ActorName.IsEmpty(), TEXT("Stop Play first: the cloth asset is made in the editor."));
	if (Edit.Code)
	{
		Bridge.SendAutomationError(Socket, RequestId, Edit.Message, Edit.Code);
		return true;
	}
	UE::Geometry::FDynamicMesh3 Surface;
	FString SourceName = TEXT("Panel"), MaterialPath;
	const FString MeshPath = GetJsonStringField(Payload, TEXT("staticMeshPath"));
	if (!MeshPath.IsEmpty())
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(McpHandlerUtils::ResolveObjectFromPath(MeshPath));
		const FMeshDescription* Description = McpHandlerUtils::MeshSource(Mesh);
		if (!Description)
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is not a static mesh with source geometry."), *MeshPath), TEXT("ASSET_NOT_FOUND"));
			return true;
		}
		FMeshDescriptionToDynamicMesh().Convert(Description, Surface);
		SourceName = Mesh->GetName();
		UMaterialInterface* Material = Mesh->GetMaterial(0);
		MaterialPath = Material ? Material->GetPathName() : FString();
	}
	else
	{
		// A panel hanging in the XZ plane, its top edge at z = sizeCm.y.
		const FVector Size = ExtractVectorField(Payload, TEXT("sizeCm"), FVector(200.0, 200.0, 0.0));
		const int32 Cells = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("resolution"), 20.0)), 1, 200);
		UE::Geometry::FRectangleMeshGenerator Panel;
		Panel.Origin = FVector3d(0.0, 0.0, Size.Y * 0.5);
		Panel.Normal = FVector3f(0.f, -1.f, 0.f);
		Panel.IndicesMap = UE::Geometry::FIndex2i(0, 2);
		Panel.Width = FMath::Max(Size.X, 1.0);
		Panel.Height = FMath::Max(Size.Y, 1.0);
		Panel.WidthVertexCount = Panel.HeightVertexCount = Cells + 1;
		Surface.Copy(&Panel.Generate());
	}
	if (Surface.TriangleCount() == 0)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The source has no triangles to make cloth of."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	int32 Pinned = 0;
	const TSharedRef<FManagedArrayCollection> Collection = MakeCollection(Surface, MaterialPath, FMath::Clamp(GetJsonNumberField(Payload, TEXT("pinPercent"), 2.0), 0.0, 100.0),
		GetJsonStringField(Payload, TEXT("pinSide"), TEXT("top")) == TEXT("left"), FMath::Max(GetJsonNumberField(Payload, TEXT("maxDistanceCm"), 1000.0), 0.0), Pinned);

	FString PackageName = GetJsonStringField(Payload, TEXT("path"), TEXT("/Game/Cloth")) / GetJsonStringField(Payload, TEXT("name"), TEXT("CA_") + SourceName);
	FString AssetName = FPackageName::GetShortName(PackageName);
	if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName))
	{
		FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().CreateUniqueAssetName(PackageName, TEXT(""), PackageName, AssetName);
	}
	FString NewError, NewCode;
	UChaosClothAsset* Asset = McpNewObjectInNewPackage<UChaosClothAsset>(PackageName, FName(*AssetName), NewError, NewCode);
	if (!Asset)
	{
		Bridge.SendAutomationError(Socket, RequestId, NewError, *NewCode);
		return true;
	}
	FText BuildError;
	Asset->Build({Collection}, nullptr, &BuildError);
	const TSharedPtr<const FChaosClothSimulationModel> Model = Asset->GetClothSimulationModel();
	if (!BuildError.IsEmpty() || !Model)
	{
		// The new asset is not left Standalone in memory under the name a retry would take.
		McpSafeOperations::McpDeleteAssetAndFile(Asset->GetPathName());
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The cloth asset did not build: %s. Nothing was made."), *BuildError.ToString()), TEXT("BUILD_FAILED"));
		return true;
	}
	FAssetRegistryModule::AssetCreated(Asset);
	Asset->MarkPackageDirty();
	const bool bSaved = McpSafeAssetSave(Asset);

	const TSharedPtr<FJsonObject> Result = Verify(Asset->GetPathName(), AsConst(*Asset).GetClothCollections(), *Model, FMath::Max(GetJsonNumberField(Payload, TEXT("maxAspectRatio"), 20.0), 1.2), false);
	Result->SetStringField(TEXT("assetPath"), Asset->GetPathName());
	Result->SetNumberField(TEXT("pinnedVertices"), Pinned);
	Result->SetBoolField(TEXT("saved"), bSaved);
	if (Edit.World)
	{
		// Placed: an actor whose root is a cloth component on the asset.
		// The step holds what the level gets. The new asset, saved, is no part of it: undo would leave it dead over its file.
		const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "MakeClothAsset", "Make Cloth Asset"));
		if (const AActor* Actor = PlaceCloth(*Edit.World, *Asset, ActorName, ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector)))
		{
			Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
		}
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Made %s: %d sim vertices, %d pinned; %s."), *Asset->GetPathName(), Model->GetNumVertices(0), Pinned,
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpCloth
#endif
