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
#include "Async/Async.h"
#include "ChaosFlesh/ChaosDeformableSolverActor.h"
#include "ChaosFlesh/FleshActor.h"
#include "ChaosFlesh/FleshAsset.h"
#include "ChaosFlesh/FleshCollection.h"
#include "ChaosFlesh/FleshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Generate/IsosurfaceStuffing.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "Spatial/FastWinding.h"
#include "Safety/McpSafeOperations.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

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

namespace
{
// The tet mesh made: the asset saved, placed when asked, and verify_flesh_asset's checks answered.
void FinishFleshAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
	TUniquePtr<FFleshCollection> Collection, double CellSize, const FString& MeshName, const FString& MeshPath)
{
	if (!Collection)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' has no inside at %.1f cm cells: close the mesh, or use smaller cells."), *MeshPath, CellSize), TEXT("NO_VOLUME"));
		return;
	}
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	const McpHandlerUtils::FEditorEdit Edit = McpHandlerUtils::EditorEdit(!ActorName.IsEmpty(), TEXT("Play started while the tet mesh was made: stop Play and make it again."));
	if (Edit.Code)
	{
		Bridge.SendAutomationError(Socket, RequestId, Edit.Message, Edit.Code);
		return;
	}
	const int32 Pinned = Pin(*Collection, FMath::Clamp(GetJsonNumberField(Payload, TEXT("pinBottomPercent"), 0.0), 0.0, 100.0));

	FString PackageName = GetJsonStringField(Payload, TEXT("path"), TEXT("/Game/Flesh")) / GetJsonStringField(Payload, TEXT("name"), TEXT("FA_") + MeshName);
	FString AssetName = FPackageName::GetShortName(PackageName);
	if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName))
	{
		FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().CreateUniqueAssetName(PackageName, TEXT(""), PackageName, AssetName);
	}
	FString NewError, NewCode;
	UFleshAsset* Asset = McpNewObjectInNewPackage<UFleshAsset>(PackageName, FName(*AssetName), NewError, NewCode);
	if (!Asset)
	{
		Bridge.SendAutomationError(Socket, RequestId, NewError, *NewCode);
		return;
	}
	Asset->SetFleshCollection(MoveTemp(Collection));
	FAssetRegistryModule::AssetCreated(Asset);
	Asset->MarkPackageDirty();
	const bool bSaved = McpSafeAssetSave(Asset);

	const TSharedPtr<FJsonObject> Result = Verify(Asset->GetPathName(), *Asset->GetFleshCollection(), FMath::Max(GetJsonNumberField(Payload, TEXT("maxAspectRatio"), 25.0), 1.5));
	Result->SetStringField(TEXT("assetPath"), Asset->GetPathName());
	Result->SetNumberField(TEXT("cellSizeCm"), CellSize);
	Result->SetNumberField(TEXT("pinnedVertices"), Pinned);
	Result->SetBoolField(TEXT("saved"), bSaved);
	if (UWorld* World = Edit.World)
	{
		// Placed: a flesh actor on the asset, simulated by a deformable solver of its own.
		// The step holds what the level gets. The new asset, saved, is no part of it: undo would leave it dead over its file.
		const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "MakeFleshAsset", "Make Flesh Asset"));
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
		else
		{
			// One without the other simulates nothing: the one that spawned goes, and the reply says why.
			for (AActor* Spawned : {static_cast<AActor*>(Actor), static_cast<AActor*>(Solver)})
			{
				if (Spawned)
				{
					World->EditorDestroyActor(Spawned, true);
				}
			}
			Result->SetStringField(TEXT("placeError"), FString::Printf(TEXT("The %s could not be spawned, so nothing was placed."), Actor ? TEXT("deformable solver") : TEXT("flesh actor")));
		}
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Made %s: %d tetrahedra at %.1f cm cells, %d pinned; %s."), *Asset->GetPathName(),
		static_cast<int32>(Result->GetNumberField(TEXT("tetrahedra"))), CellSize, Pinned, *Result->GetStringField(TEXT("verdict"))), Result);
}
} // namespace

bool HandleMakeFleshAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const McpHandlerUtils::FEditorEdit Edit = McpHandlerUtils::EditorEdit(!GetJsonStringField(Payload, TEXT("actorName")).IsEmpty(),
		TEXT("Stop Play first: the flesh asset is made in the editor."));
	if (Edit.Code)
	{
		Bridge.SendAutomationError(Socket, RequestId, Edit.Message, Edit.Code);
		return true;
	}
	const FString MeshPath = GetJsonStringField(Payload, TEXT("staticMeshPath"));
	UStaticMesh* Mesh = Cast<UStaticMesh>(McpHandlerUtils::ResolveObjectFromPath(MeshPath));
	const FMeshDescription* Description = McpHandlerUtils::MeshSource(Mesh);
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
	// The tet mesh is filled on a worker (up to 256 cells along the longest side is some 16.7 million implicit
	// evaluations, each a nearest-point query and a winding number: seconds to minutes the editor stood still); the
	// asset is made back on the game thread.
	const TWeakObjectPtr<UEngineWireSubsystem> Owner(&Bridge);
	const FString MeshName = Mesh->GetName();
	Async(EAsyncExecution::ThreadPool, [Surface = MoveTemp(Surface), CellSize, Owner, MeshName, MeshPath, RequestId, Payload, Socket]() mutable
	{
		TUniquePtr<FFleshCollection> Collection = Tetrahedralize(Surface, CellSize);
		AsyncTask(ENamedThreads::GameThread, [Collection = MoveTemp(Collection), CellSize, Owner, MeshName, MeshPath, RequestId, Payload, Socket]() mutable
		{
			if (UEngineWireSubsystem* Bridge = Owner.Get())
			{
				// Made as the request: the caller's paths, save checks, undo and change journal hold for the asset it saves.
				// The reply may run on the editor's next tick, so it holds what it uses.
				const TSharedRef<TUniquePtr<FFleshCollection>> Held = MakeShared<TUniquePtr<FFleshCollection>>(MoveTemp(Collection));
				Bridge->RunLatentReply(RequestId, TEXT("animation_physics make_flesh_asset"), [Bridge, RequestId, Payload, Socket, Held, CellSize, MeshName, MeshPath]()
					{ FinishFleshAsset(*Bridge, RequestId, Payload, Socket, MoveTemp(*Held), CellSize, MeshName, MeshPath); });
			}
		});
	});
	return true;
}
} // namespace McpFlesh
#endif
