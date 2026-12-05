// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence make_ndisplay_config: an LED wall as an nDisplay config. The wall is columns x rows panels, each a
// plane mesh component of the root actor facing its default view point from distanceCm away; each panel is a cluster
// node with one viewport filling its window, warped onto its panel by the mesh projection policy. Nodes go to the
// hosts given in turn, and nodes sharing a host get windows side by side. The config is made the way the nDisplay
// editor makes one (its factory, then nodes and viewports as its JSON importer builds them), compiled and saved, then
// verify_ndisplay_config's checks answer.

#include "NDisplay/McpNDisplay.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"

#if MCP_HAS_NDISPLAY
#include "AssetToolsModule.h"
#include "Blueprints/DisplayClusterBlueprint.h"
#include "Components/DisplayClusterScreenComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DisplayClusterConfigurationTypes.h"
#include "DisplayClusterConfigurationTypes_Viewport.h"
#include "DisplayClusterRootActor.h"
#include "Editor.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "Factories/Factory.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperations.h"
#endif

namespace McpNDisplay
{
#if MCP_HAS_NDISPLAY
namespace
{
FVector2D Pair(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, FVector2D Default)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (Payload->TryGetObjectField(Field, Object) && Object && Object->IsValid())
	{
		return FVector2D(GetJsonNumberField(*Object, TEXT("x"), Default.X), GetJsonNumberField(*Object, TEXT("y"), Default.Y));
	}
	return Default;
}

// The wall's panels as mesh components, centred on the view point's line of sight, bottom row on the floor.
void AddPanels(UDisplayClusterBlueprint& Blueprint, int32 Columns, int32 Rows, FVector2D Panel, double Distance, TArray<FString>& OutNames)
{
	USimpleConstructionScript* Script = Blueprint.SimpleConstructionScript;
	// The factory's starter screen goes; the wall's panels replace it. The nodes are listed first: removing one changes
	// the list GetAllNodes reads.
	const TArray<USCS_Node*> Existing = Script->GetAllNodes();
	for (USCS_Node* Node : Existing)
	{
		if (Node && Node->ComponentClass && Node->ComponentClass->IsChildOf(UDisplayClusterScreenComponent::StaticClass()))
		{
			Script->RemoveNode(Node);
		}
	}
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	for (int32 Row = 0; Row < Rows; ++Row)
	{
		for (int32 Column = 0; Column < Columns; ++Column)
		{
			const FString Name = FString::Printf(TEXT("Panel_%d_%d"), Column, Row);
			USCS_Node* Node = Script->CreateNode(UStaticMeshComponent::StaticClass(), *Name);
			UStaticMeshComponent* Mesh = CastChecked<UStaticMeshComponent>(Node->ComponentTemplate);
			Mesh->SetStaticMesh(Plane);
			// The plane lies in X and Y facing +Z; pitched up 90 degrees it stands facing -X, toward the view point. Its
			// local X is then the height and Y the width (the plane is 100 cm square).
			Mesh->SetRelativeRotation(FRotator(90.0, 0.0, 0.0));
			Mesh->SetRelativeLocation(FVector(Distance, (Column - (Columns - 1) * 0.5) * Panel.X, (Row + 0.5) * Panel.Y));
			Mesh->SetRelativeScale3D(FVector(Panel.Y / 100.0, Panel.X / 100.0, 1.0));
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Script->AddNode(Node);
			OutNames.Add(Name);
		}
	}
}
} // namespace

bool HandleMakeNDisplayConfig(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const int32 Columns = static_cast<int32>(GetJsonNumberField(Payload, TEXT("columns"), 2.0));
	const int32 Rows = static_cast<int32>(GetJsonNumberField(Payload, TEXT("rows"), 1.0));
	const FVector2D Panel = Pair(Payload, TEXT("panelSizeCm"), FVector2D(500.0, 300.0));
	const FVector2D Pixels = Pair(Payload, TEXT("resolution"), FVector2D(1920.0, 1080.0));
	TArray<FString> Hosts = McpGetStringListField(Payload, TEXT("hosts"), TEXT("host"));
	Hosts = Hosts.IsEmpty() ? TArray<FString>{TEXT("127.0.0.1")} : Hosts;
	UClass* FactoryClass = LoadClass<UFactory>(nullptr, TEXT("/Script/DisplayClusterConfigurator.DisplayClusterConfiguratorFactory"));
	if (Columns < 1 || Columns > 16 || Rows < 1 || Rows > 8 || Panel.X < 10.0 || Panel.Y < 10.0 || Pixels.X < 64.0 || Pixels.Y < 64.0 || Pixels.X > 16384.0 || Pixels.Y > 16384.0)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("A wall is 1 to 16 columns by 1 to 8 rows of panels at least 10 cm across, each 64 to 16384 pixels a side."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	if (!GetJsonStringField(Payload, TEXT("actorName")).IsEmpty() && !FApp::CanEverRender())
	{
		// A placed root actor starts its nDisplay preview at once, and the preview's warp shaders exist only where the
		// editor renders: without a renderer (-nullrhi) the engine asserts. Nothing is made.
		Bridge.SendAutomationError(Socket, RequestId, TEXT("This editor has no renderer (-nullrhi), and a placed nDisplay root actor renders its preview at once: make the config without actorName, or place it from an editor that renders."), TEXT("NO_RENDERER"));
		return true;
	}
	if (!FactoryClass)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The nDisplay editor (DisplayClusterConfigurator) is not loaded."), TEXT("NDISPLAY_NOT_BUILT"));
		return true;
	}
	FString PackageName = GetJsonStringField(Payload, TEXT("path"), TEXT("/Game/nDisplay")) / GetJsonStringField(Payload, TEXT("name"), TEXT("NDC_Wall"));
	FString AssetName = FPackageName::GetShortName(PackageName);
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName))
	{
		AssetTools.CreateUniqueAssetName(PackageName, TEXT(""), PackageName, AssetName);
	}
	FString MakeError, MakeCode;
	UDisplayClusterBlueprint* Blueprint = Cast<UDisplayClusterBlueprint>(McpCreateAssetChecked(AssetName, FPackageName::GetLongPackagePath(PackageName),
		UDisplayClusterBlueprint::StaticClass(), NewObject<UFactory>(GetTransientPackage(), FactoryClass), MakeError, MakeCode));
	if (!Blueprint)
	{
		Bridge.SendAutomationError(Socket, RequestId, MakeError, *MakeCode);
		return true;
	}
	UDisplayClusterConfigurationData* Config = Blueprint->GetOrLoadConfig();
	if (!Config || !Config->Cluster)
	{
		McpSafeOperations::McpDeleteAssetAndFile(Blueprint->GetOutermost()->GetName());  // nothing half-built is left
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The nDisplay factory made no config, so nothing was kept."), TEXT("BUILD_FAILED"));
		return true;
	}
	TArray<FString> PanelNames;
	AddPanels(*Blueprint, Columns, Rows, Panel, FMath::Max(GetJsonNumberField(Payload, TEXT("distanceCm"), 500.0), 50.0), PanelNames);

	UDisplayClusterConfigurationCluster* Cluster = Config->Cluster;
	Cluster->Modify();
	Cluster->Nodes.Reset();
	TMap<FString, int32> WindowsOnHost;
	for (int32 Index = 0; Index < PanelNames.Num(); ++Index)
	{
		const FString NodeName = FString::Printf(TEXT("Node_%d"), Index);
		UDisplayClusterConfigurationClusterNode* Node = NewObject<UDisplayClusterConfigurationClusterNode>(Cluster, *NodeName, RF_Transactional);
		Node->Host = Hosts[Index % Hosts.Num()];
		int32& Slot = WindowsOnHost.FindOrAdd(Node->Host);
		Node->WindowRect = FDisplayClusterConfigurationRectangle(Slot++ * static_cast<int32>(Pixels.X), 0, static_cast<int32>(Pixels.X), static_cast<int32>(Pixels.Y));
		Node->bIsFullscreen = false;
		UDisplayClusterConfigurationViewport* Viewport = NewObject<UDisplayClusterConfigurationViewport>(Node, *(TEXT("VP_") + PanelNames[Index]),
			RF_Transactional | RF_ArchetypeObject | RF_Public);
		Viewport->Region = FDisplayClusterConfigurationRectangle(0, 0, static_cast<int32>(Pixels.X), static_cast<int32>(Pixels.Y));
		Viewport->ProjectionPolicy.Type = TEXT("Mesh");
		Viewport->ProjectionPolicy.Parameters.Add(TEXT("mesh_component"), PanelNames[Index]);
		Node->Viewports.Add(Viewport->GetName(), Viewport);
		Cluster->Nodes.Add(NodeName, Node);
	}
	Cluster->PrimaryNode.Id = TEXT("Node_0");
	FKismetEditorUtilities::CompileBlueprint(Blueprint);

	ADisplayClusterRootActor* Actor = nullptr;
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!ActorName.IsEmpty() && World)
	{
		const FVector Location = ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector);
		Actor = World->SpawnActor<ADisplayClusterRootActor>(Blueprint->GeneratedClass, Location, FRotator::ZeroRotator);
		if (!Actor)
		{
			// Placed before the save, so a refusal keeps nothing: the new config goes with its file.
			const FString Made = Blueprint->GetPathName();
			McpSafeOperations::McpDeleteAssetAndFile(Blueprint->GetOutermost()->GetName());
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The root actor of %s could not be placed in the level, so the config was not kept."), *Made), TEXT("SPAWN_FAILED"));
			return true;
		}
		Actor->SetActorLabel(ActorName);
	}
	const bool bSaved = McpSafeAssetSave(Blueprint);
	const TSharedPtr<FJsonObject> Result = Verify(*Blueprint->GetOrLoadConfig(), ComponentsOf(Blueprint, nullptr), Blueprint->GetPathName());
	Result->SetStringField(TEXT("assetPath"), Blueprint->GetPathName());
	Result->SetNumberField(TEXT("panels"), PanelNames.Num());
	Result->SetNumberField(TEXT("wallWidthCm"), Columns * Panel.X);
	Result->SetNumberField(TEXT("wallHeightCm"), Rows * Panel.Y);
	Result->SetBoolField(TEXT("saved"), bSaved);
	Result->SetStringField(TEXT("actorName"), Actor ? Actor->GetActorLabel() : FString());
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Made %s: a %dx%d wall on %d nodes; %s."), *Blueprint->GetName(), Columns, Rows,
		PanelNames.Num(), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
#else
bool HandleMakeNDisplayConfig(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's nDisplay plugin lacks the API EngineWire's nDisplay bridge is written against (configuration data created from code), so nothing of it was linked: use a newer engine."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}
#endif
} // namespace McpNDisplay
