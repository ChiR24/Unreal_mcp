// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics make_flesh_asset: a static mesh becomes a Chaos Flesh asset. The mesh's inside is filled with
// tetrahedra by isosurface stuffing (Labelle and Shewchuk), the engine's own tet mesher, on a lattice of cells
// across the mesh's longest side; the inside is where the mesh's winding number passes one half, so open or
// overlapping meshes still have one, and the surface is cut at the mesh's own surface. The vertices in the bottom
// pinBottomPercent of the height can be made kinematic so the body stands. The asset is saved, optionally placed with a
// deformable solver that simulates it, and verify_flesh_asset's checks answer.

#include "Flesh/McpFlesh.h"

#include "EngineWireSubsystem.h"

#if MCP_HAS_FLESH
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "ChaosFlesh/ChaosDeformableSolverActor.h"
#include "ChaosFlesh/FleshActor.h"
#include "ChaosFlesh/FleshAsset.h"
#include "ChaosFlesh/FleshCollection.h"
#include "ChaosFlesh/FleshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Generate/IsosurfaceStuffing.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "Spatial/FastWinding.h"

namespace McpFlesh
{
TUniquePtr<FFleshCollection> Tetrahedralize(const UE::Geometry::FDynamicMesh3& Surface, double CellSize)
{
	UE::Geometry::FDynamicMeshAABBTree3 Spatial(&Surface);
	UE::Geometry::TFastWindingTree<UE::Geometry::FDynamicMesh3> Winding(&Spatial);
	UE::Geometry::TIsosurfaceStuffing<double> Stuffing;
	Stuffing.Bounds = FBox(Spatial.GetBoundingBox()).ExpandBy(CellSize);
	Stuffing.CellSize = CellSize;
	Stuffing.IsoValue = 0.0;
	Stuffing.Implicit = [&Spatial, &Winding](FVector3d Position)
	{
		return FVector3d::Distance(Spatial.FindNearestPoint(Position), Position) * FMathd::SignNonZero(Winding.FastWindingNumber(Position) - 0.5);
	};
	Stuffing.Generate();
	if (Stuffing.Tets.IsEmpty())
	{
		return nullptr;
	}
	TArray<FVector> Vertices(Stuffing.Vertices);
	return TUniquePtr<FFleshCollection>(FFleshCollection::NewFleshCollection(Vertices, Stuffing.Tets));
}

namespace
{

int32 Pin(FFleshCollection& Collection, double BottomPercent)
{
	const TManagedArray<FVector3f>& Vertex = Collection.GetAttribute<FVector3f>(TEXT("Vertex"), FGeometryCollection::VerticesGroup);
	if (BottomPercent <= 0.0 || Vertex.Num() == 0)
	{
		return 0;
	}
	float Low = TNumericLimits<float>::Max(), High = -TNumericLimits<float>::Max();
	for (const FVector3f& Each : Vertex)
	{
		Low = FMath::Min(Low, Each.Z);
		High = FMath::Max(High, Each.Z);
	}
	const float Cut = Low + (High - Low) * static_cast<float>(BottomPercent / 100.0);
	TArray<int32> Pinned;
	for (int32 Index = 0; Index < Vertex.Num(); ++Index)
	{
		if (Vertex[Index].Z <= Cut + KINDA_SMALL_NUMBER)
		{
			Pinned.Add(Index);
		}
	}
	GeometryCollection::Facades::FVertexBoneWeightsFacade Weights(Collection);
	Weights.DefineSchema();
	Weights.SetVertexArrayKinematic(Pinned);
	return Pinned.Num();
}
} // namespace

bool HandleMakeFleshAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World || GEditor->PlayWorld)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Stop Play first: the flesh asset is made in the editor."), TEXT("PIE_ACTIVE"));
		return true;
	}
	const FString MeshPath = GetJsonStringField(Payload, TEXT("staticMeshPath"));
	UStaticMesh* Mesh = Cast<UStaticMesh>(McpHandlerUtils::ResolveObjectFromPath(MeshPath));
	const FMeshDescription* Description = Mesh ? Mesh->GetMeshDescription(0) : nullptr;
	if (!Description)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is not a static mesh with source geometry."), *MeshPath), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	UE::Geometry::FDynamicMesh3 Surface;
	FMeshDescriptionToDynamicMesh().Convert(Description, Surface);
	const double Longest = Surface.GetBounds().MaxDim();
	const int32 Cells = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("resolution"), 12.0)), 2, 128);
	const double CellSize = GetJsonNumberField(Payload, TEXT("cellSizeCm"), Longest / Cells);
	if (Surface.TriangleCount() == 0 || CellSize <= 0.0 || Longest / CellSize > 256.0)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("A %.1f cm cell does not fit '%s' (%.1f cm across): keep 1 to 256 cells along it."), CellSize, *MeshPath, Longest),
			TEXT("INVALID_ARGUMENT"));
		return true;
	}
	TUniquePtr<FFleshCollection> Collection = Tetrahedralize(Surface, CellSize);
	if (!Collection)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' has no inside at %.1f cm cells: close the mesh, or use smaller cells."), *MeshPath, CellSize), TEXT("NO_VOLUME"));
		return true;
	}
	const int32 Pinned = Pin(*Collection, FMath::Clamp(GetJsonNumberField(Payload, TEXT("pinBottomPercent"), 0.0), 0.0, 100.0));

	FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "MakeFleshAsset", "Make Flesh Asset"));
	FString PackageName = GetJsonStringField(Payload, TEXT("path"), TEXT("/Game/Flesh")) / GetJsonStringField(Payload, TEXT("name"), TEXT("FA_") + Mesh->GetName());
	FString AssetName = FPackageName::GetShortName(PackageName);
	if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName))
	{
		FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().CreateUniqueAssetName(PackageName, TEXT(""), PackageName, AssetName);
	}
	UFleshAsset* Asset = NewObject<UFleshAsset>(CreatePackage(*PackageName), FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional);
	Asset->SetFleshCollection(MoveTemp(Collection));
	FAssetRegistryModule::AssetCreated(Asset);
	Asset->MarkPackageDirty();
	const bool bSaved = UEditorAssetLibrary::SaveLoadedAsset(Asset, false);

	const TSharedPtr<FJsonObject> Result = Verify(Asset->GetPathName(), *Asset->GetFleshCollection(), FMath::Max(GetJsonNumberField(Payload, TEXT("maxAspectRatio"), 25.0), 1.5));
	Result->SetStringField(TEXT("assetPath"), Asset->GetPathName());
	Result->SetNumberField(TEXT("cellSizeCm"), CellSize);
	Result->SetNumberField(TEXT("pinnedVertices"), Pinned);
	Result->SetBoolField(TEXT("saved"), bSaved);
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	if (!ActorName.IsEmpty())
	{
		// Placed: a flesh actor on the asset, simulated by a deformable solver of its own.
		FActorSpawnParameters Params;
		Params.Name = MakeUniqueObjectName(World->GetCurrentLevel(), AFleshActor::StaticClass(), FName(*ActorName));
		const FVector Location = ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector);
		AFleshActor* Actor = World->SpawnActor<AFleshActor>(Location, FRotator::ZeroRotator, Params);
		FActorSpawnParameters SolverParams;
		SolverParams.Name = MakeUniqueObjectName(World->GetCurrentLevel(), ADeformableSolverActor::StaticClass(), FName(*(ActorName + TEXT("_Solver"))));
		ADeformableSolverActor* Solver = World->SpawnActor<ADeformableSolverActor>(Location, FRotator::ZeroRotator, SolverParams);
		if (Actor && Solver)
		{
			Actor->SetActorLabel(ActorName);
			Solver->SetActorLabel(ActorName + TEXT("_Solver"));
			Actor->GetFleshComponent()->SetRestCollection(Asset);
			Actor->GetFleshComponent()->EnableSimulationFromActor(Solver);
			Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
			Result->SetStringField(TEXT("solverName"), Solver->GetActorLabel());
		}
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Made %s: %d tetrahedra at %.1f cm cells, %d pinned; %s."), *Asset->GetPathName(),
		static_cast<int32>(Result->GetNumberField(TEXT("tetrahedra"))), CellSize, Pinned, *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpFlesh
#endif
