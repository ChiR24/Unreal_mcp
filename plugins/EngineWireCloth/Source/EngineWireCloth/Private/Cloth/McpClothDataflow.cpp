// Copyright (c) 2025 EngineWire Contributors
//
// verify_cloth_dataflow and make_cloth_dataflow: a cloth asset made by a Dataflow graph, checked as the graph stands.
// The graph is walked back from the asset's cloth terminal (what feeds it, what is left over, which collection inputs
// are open), evaluated afresh into a scratch asset (node errors, an empty result), the asset compared with that result
// (stale when they differ), and the fresh cloth put through verify_cloth_asset's checks.

#include "Cloth/McpCloth.h"

#include "EngineWireSubsystem.h"

#if MCP_HAS_CLOTH_DATAFLOW
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothSimulationModel.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Dataflow/DataflowGraph.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowTerminalNode.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "Safety/McpSafeOperations.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

namespace McpCloth
{
namespace
{
// Folds values into a running checksum, each rounded to Unit first so float noise in an unchanged build reads equal.
uint32 Fold(uint32 Crc, TConstArrayView<FVector3f> Values, float Unit)
{
	for (const FVector3f& Value : Values)
	{
		const FIntVector Q(FMath::RoundToInt(Value.X / Unit), FMath::RoundToInt(Value.Y / Unit), FMath::RoundToInt(Value.Z / Unit));
		Crc = FCrc::MemCrc32(&Q, sizeof(Q), Crc);
	}
	return Crc;
}

// What tells two cloth builds apart: per LOD, the sim and render mesh sizes and the weight maps, and a checksum of
// what they hold (sim and render positions to 0.01 cm, faces, each weight map's values, and the config properties).
// Sizes and map names alone let a graph whose weights, config or positions changed pass as not stale.
FString Shape(const TArray<TSharedRef<const FManagedArrayCollection>>& Lods)
{
	TArray<FString> Parts;
	for (int32 Lod = 0; Lod < Lods.Num(); ++Lod)
	{
		const UE::Chaos::ClothAsset::FCollectionClothConstFacade Cloth(Lods[Lod]);
		uint32 Crc = Fold(Fold(0, Cloth.GetSimPosition3D(), 0.01f), Cloth.GetRenderPosition(), 0.01f);
		const TConstArrayView<FIntVector3> Faces = Cloth.GetSimIndices3D();
		Crc = Faces.Num() ? FCrc::MemCrc32(Faces.GetData(), Faces.Num() * sizeof(FIntVector3), Crc) : Crc;
		TArray<FString> Maps;
		for (const FName Map : Cloth.GetWeightMapNames())
		{
			Maps.Add(Map.ToString());
		}
		Maps.Sort();
		for (const FString& Map : Maps)
		{
			for (const float Weight : Cloth.GetWeightMap(FName(*Map)))
			{
				const int32 Q = FMath::RoundToInt(Weight * 1000.0f);
				Crc = FCrc::MemCrc32(&Q, sizeof(Q), Crc);
			}
		}
		const ::Chaos::Softs::FCollectionPropertyConstFacade Config{TSharedPtr<const FManagedArrayCollection>(Lods[Lod])};
		TArray<FString> Properties;
		for (int32 Key = 0; Key < Config.Num(); ++Key)
		{
#if MCP_HAS_COLLECTION_PROPERTY_KEY_NAME
			const FString Name = Config.GetKeyName(Key).ToString();
#else
			const FString Name = Config.GetKey(Key);
#endif
			const FVector3f Low = Config.GetLowValue<FVector3f>(Key), High = Config.GetHighValue<FVector3f>(Key);
			Properties.Add(FString::Printf(TEXT("%s=%g,%g,%g/%g,%g,%g/%s"), *Name, Low.X, Low.Y, Low.Z, High.X, High.Y, High.Z, *Config.GetStringValue(Key)));
		}
		Properties.Sort();
		for (const FString& Property : Properties)
		{
			Crc = FCrc::StrCrc32(*Property, Crc);
		}
		Parts.Add(FString::Printf(TEXT("LOD %d: %d sim vertices, %d sim faces, %d render vertices, maps [%s], %d config properties, content %08x"), Lod,
			Cloth.GetNumSimVertices3D(), Cloth.GetNumSimFaces(), Cloth.GetNumRenderVertices(), *FString::Join(Maps, TEXT(", ")), Properties.Num(), Crc));
	}
	return FString::Join(Parts, TEXT("; "));
}
} // namespace

TSharedPtr<FJsonObject> VerifyDataflow(UChaosClothAsset& Asset, double MaxAspectRatio)
{
	using McpFindings::Finding;
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Problems, Notes, Rows;
	UDataflow* Graph = Asset.GetDataflow();
	const TSharedPtr<UE::Dataflow::FGraph> Flow = Graph ? Graph->GetDataflow() : nullptr;
	FName Terminal = Asset.GetDataflowInstance().GetDataflowTerminal();
	TSharedPtr<FDataflowNode> Term = Flow ? Flow->FindFilteredNode(FDataflowTerminalNode::StaticType(), Terminal) : nullptr;
	if (Flow && !Term && Flow->GetFilteredNodes(FDataflowTerminalNode::StaticType()).Num() == 1)
	{
		Term = Flow->GetFilteredNodes(FDataflowTerminalNode::StaticType())[0];  // the graph's only terminal, though the asset names none
		Terminal = Term->GetName();
	}
	McpFindings::Finding(Problems, TEXT("no_dataflow"), Flow ? 0 : 1, TEXT("The asset has no Dataflow graph: it is built some other way."));
	McpFindings::Finding(Problems, TEXT("no_terminal"), Flow && !Term ? 1 : 0, FString::Printf(TEXT("The graph has no cloth terminal named '%s' to build the asset."), *Terminal.ToString()));

	// Back from the terminal: what feeds it, and the collection inputs left open on the way.
	TSet<const FDataflowNode*> Fed;
	TArray<FString> Open;
	TArray<const FDataflowNode*> Walk;
	if (Term)
	{
		Walk.Add(Term.Get());
		Fed.Add(Term.Get());
	}
	while (!Walk.IsEmpty())
	{
		const FDataflowNode* Node = Walk.Pop();
		for (const FDataflowInput* Input : Node->GetInputs())
		{
			const FDataflowOutput* From = Input ? Input->GetConnection() : nullptr;
			if (!From && Input && (Node == Term.Get() || Input->GetName() == TEXT("Collection")))
			{
				Open.Add(FString::Printf(TEXT("%s.%s"), *Node->GetName().ToString(), *Input->GetName().ToString()));
			}
			if (From && From->GetOwningNode() && !Fed.Contains(From->GetOwningNode()))
			{
				Fed.Add(From->GetOwningNode());
				Walk.Add(From->GetOwningNode());
			}
		}
	}
	TArray<FString> Dead;
	for (const TSharedPtr<FDataflowNode>& Node : Flow ? Flow->GetNodes() : TArray<TSharedPtr<FDataflowNode>>())
	{
		const bool bFed = Fed.Contains(Node.Get());
		if (!bFed)
		{
			Dead.Add(Node->GetName().ToString());
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("node"), Node->GetName().ToString());
		Row->SetStringField(TEXT("type"), Node->GetType().ToString());
		Row->SetBoolField(TEXT("feedsTerminal"), bFed);
		Row->SetBoolField(TEXT("active"), Node->IsActive());
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	McpFindings::Finding(Problems, TEXT("open_inputs"), Open.Num(), TEXT("Collection inputs on the way to the terminal with nothing wired in: an empty cloth flows on from them."), Open);
	McpFindings::Finding(Notes, TEXT("dead_nodes"), Dead.Num(), TEXT("Nodes that do not feed the terminal: they change nothing in the asset."), Dead);

	// The graph evaluated afresh into a scratch asset, and the asset held against it.
	if (Graph && Term)
	{
		UChaosClothAsset* Fresh = NewObject<UChaosClothAsset>(GetTransientPackage());
		TArray<FString> Errors, Warnings;
		const bool bRan = EvaluateDataflow(*Graph, Terminal, *Fresh, Errors, Warnings);
		const TSharedPtr<const FChaosClothSimulationModel> Model = Fresh->GetClothSimulationModel();
		const bool bEmpty = !bRan || !Model || Model->GetNumLods() == 0 || Model->GetNumVertices(0) == 0;
		McpFindings::Finding(Problems, TEXT("terminal_off"), bRan ? 0 : 1, TEXT("The cloth terminal is turned off: the graph builds nothing."));
		McpFindings::Finding(Problems, TEXT("node_errors"), Errors.Num(), TEXT("Nodes that failed when the graph was evaluated."), Errors);
		McpFindings::Finding(Notes, TEXT("node_warnings"), Warnings.Num(), TEXT("Nodes that warned when the graph was evaluated."), Warnings);
		McpFindings::Finding(Problems, TEXT("empty_output"), bRan && bEmpty ? 1 : 0, TEXT("The graph builds a cloth with no simulated vertices."));
		const FString Now = Shape(AsConst(*Fresh).GetClothCollections()), Held = Shape(AsConst(Asset).GetClothCollections());
		McpFindings::Finding(Problems, TEXT("stale_asset"), bRan && Now != Held ? 1 : 0, TEXT("The asset differs from what its graph makes now: re-evaluate the terminal and save."),
			{FString::Printf(TEXT("asset: %s"), *Held), FString::Printf(TEXT("graph: %s"), *Now)});
		if (!bEmpty)
		{
			const TSharedPtr<FJsonObject> Cloth = Verify(Asset.GetPathName(), AsConst(*Fresh).GetClothCollections(), *Model, MaxAspectRatio, Fresh->GetPhysicsAsset() != nullptr);
			McpFindings::Finding(Problems, TEXT("cloth_problems"), Cloth->GetStringField(TEXT("verdict")) == TEXT("ok") ? 0 : 1, TEXT("The cloth the graph makes fails verify_cloth_asset's checks (see cloth)."));
			Out->SetObjectField(TEXT("cloth"), Cloth);
		}
		Fresh->MarkAsGarbage();
	}
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("assetPath"), Asset.GetPathName());
	Out->SetStringField(TEXT("dataflowPath"), Graph ? Graph->GetPathName() : FString());
	Out->SetStringField(TEXT("terminal"), Term ? Terminal.ToString() : FString());
	Out->SetNumberField(TEXT("nodes"), Rows.Num());
	Out->SetArrayField(TEXT("rows"), Rows);
	return Out;
}

bool HandleVerifyClothDataflow(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Path = GetJsonStringField(Payload, TEXT("assetPath"));
	UChaosClothAsset* Asset = Cast<UChaosClothAsset>(McpHandlerUtils::ResolveObjectFromPath(Path));
	if (!Asset)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is not a cloth asset."), *Path), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	const TSharedPtr<FJsonObject> Result = VerifyDataflow(*Asset, FMath::Max(GetJsonNumberField(Payload, TEXT("maxAspectRatio"), 20.0), 1.2));
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d Dataflow nodes; %s."), *Asset->GetName(), static_cast<int32>(Result->GetNumberField(TEXT("nodes"))),
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleMakeClothDataflow(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	const McpHandlerUtils::FEditorEdit Edit = McpHandlerUtils::EditorEdit(!ActorName.IsEmpty(), TEXT("Stop Play first: the cloth Dataflow is made in the editor."));
	if (Edit.Code)
	{
		Bridge.SendAutomationError(Socket, RequestId, Edit.Message, Edit.Code);
		return true;
	}
	const FString MeshPath = GetJsonStringField(Payload, TEXT("staticMeshPath"));
	const UStaticMesh* Mesh = Cast<UStaticMesh>(McpHandlerUtils::ResolveObjectFromPath(MeshPath));
	if (!McpHandlerUtils::MeshSource(Mesh))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is not a static mesh with source geometry."), *MeshPath), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	// The cloth asset and its graph, side by side (CA_<name> and DF_<name> by default), each made unique when taken.
	FAssetToolsModule& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools"));
	const FString Folder = GetJsonStringField(Payload, TEXT("path"), TEXT("/Game/Cloth"));
	const FString Name = GetJsonStringField(Payload, TEXT("name"), TEXT("CA_") + Mesh->GetName());
	const auto Unique = [&Tools](FString PackageName, FString& OutAsset)
	{
		OutAsset = FPackageName::GetShortName(PackageName);
		if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName))
		{
			Tools.Get().CreateUniqueAssetName(PackageName, TEXT(""), PackageName, OutAsset);
		}
		return PackageName;
	};
	FString AssetName, GraphName;
	const FString AssetPackage = Unique(Folder / Name, AssetName);
	const FString GraphPackage = Unique(Folder / GetJsonStringField(Payload, TEXT("dataflowName"), TEXT("DF_") + Name.Replace(TEXT("CA_"), TEXT(""))), GraphName);
	if (!FPackageName::IsValidLongPackageName(AssetPackage) || !FPackageName::IsValidLongPackageName(GraphPackage))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is no asset path (/Game/...)."), *AssetPackage), TEXT("INVALID_ARGUMENT"));
		return true;
	}

	FString NewError, NewCode;
	UPackage* GraphOuter = McpCreatePackageForNewAsset(GraphPackage, NewError, NewCode);
	UPackage* AssetOuter = GraphOuter ? McpCreatePackageForNewAsset(AssetPackage, NewError, NewCode) : nullptr;
	// A refusal leaves no new package behind in memory, where a later make at the same path would find it taken.
	const auto Discard = [](UPackage* Package) { if (Package) { Package->ClearFlags(RF_Standalone); Package->MarkAsGarbage(); } };
	if (!AssetOuter)
	{
		Discard(GraphOuter);
		Bridge.SendAutomationError(Socket, RequestId, NewError, *NewCode);
		return true;
	}
	UDataflow* Graph = NewObject<UDataflow>(GraphOuter, FName(*GraphName), RF_Public | RF_Standalone | RF_Transactional);
	UChaosClothAsset* Asset = NewObject<UChaosClothAsset>(AssetOuter, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional);
	int32 Pinned = 0;
	const FString Failed = BuildDataflow(*Graph, *Asset, *Mesh, FMath::Clamp(GetJsonNumberField(Payload, TEXT("pinPercent"), 2.0), 0.0, 100.0),
		GetJsonStringField(Payload, TEXT("pinSide"), TEXT("top")) == TEXT("left"), FMath::Max(GetJsonNumberField(Payload, TEXT("maxDistanceCm"), 1000.0), 0.0), Pinned);
	if (!Failed.IsEmpty())
	{
		Graph->ClearFlags(RF_Standalone);
		Asset->ClearFlags(RF_Standalone);
		Discard(GraphOuter);
		Discard(AssetOuter);
		Bridge.SendAutomationError(Socket, RequestId, Failed, TEXT("BUILD_FAILED"));
		return true;
	}
	FAssetRegistryModule::AssetCreated(Graph);
	FAssetRegistryModule::AssetCreated(Asset);
	Asset->MarkPackageDirty();
	const bool bSaved = McpSafeAssetSave(Graph) && McpSafeAssetSave(Asset);

	const TSharedPtr<FJsonObject> Result = VerifyDataflow(*Asset, FMath::Max(GetJsonNumberField(Payload, TEXT("maxAspectRatio"), 20.0), 1.2));
	Result->SetNumberField(TEXT("pinnedVertices"), Pinned);
	Result->SetBoolField(TEXT("saved"), bSaved);
	// The step holds what the level gets. The new asset, saved, is no part of it: undo would leave it dead over its file.
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "MakeClothDataflow", "Make Cloth Dataflow"));
	if (const AActor* Actor = Edit.World ? PlaceCloth(*Edit.World, *Asset, ActorName, ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector)) : nullptr)
	{
		Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Made %s from the Dataflow graph %s: %d pinned; %s."), *Asset->GetName(), *Graph->GetName(), Pinned,
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpCloth
#else
namespace McpCloth
{
static bool DataflowNotBuilt(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's Dataflow lacks the API EngineWire's Dataflow cloth is written against (a context that reports node logs to code, UE 5.8 on: FeatureDetection CLOTH_DATAFLOW_API), so it was not linked: use a newer engine. The cloth asset actions (make_cloth_asset, verify_cloth_asset) still work where cloth assets do."),
		TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}

bool HandleVerifyClothDataflow(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return DataflowNotBuilt(Bridge, RequestId, Socket); }
bool HandleMakeClothDataflow(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return DataflowNotBuilt(Bridge, RequestId, Socket); }
} // namespace McpCloth
#endif
