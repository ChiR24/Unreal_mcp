// Copyright (c) 2025 EngineWire Contributors

#include "NDisplay/McpNDisplay.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_NDISPLAY
#include "Components/DisplayClusterCameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DisplayClusterConfigurationTypes.h"
#include "DisplayClusterConfigurationTypes_Viewport.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNDisplayConfigTest, "EngineWire.Cinematics.NDisplayConfig",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
UDisplayClusterConfigurationClusterNode* NdNode(UDisplayClusterConfigurationData& Config, const FString& Id, const FString& Host, int32 X)
{
	UDisplayClusterConfigurationClusterNode* Node = NewObject<UDisplayClusterConfigurationClusterNode>(Config.Cluster, *Id, RF_Transactional);
	Node->Host = Host;
	Node->WindowRect = FDisplayClusterConfigurationRectangle(X, 0, 1920, 1080);
	Config.Cluster->Nodes.Add(Id, Node);
	return Node;
}

UDisplayClusterConfigurationViewport* NdViewport(UDisplayClusterConfigurationClusterNode& Node, const FString& Id, const FString& Type, const FString& Key,
	const FString& Value, int32 X = 0, int32 W = 1920)
{
	UDisplayClusterConfigurationViewport* Viewport = NewObject<UDisplayClusterConfigurationViewport>(&Node, *Id, RF_Transactional);
	Viewport->Region = FDisplayClusterConfigurationRectangle(X, 0, W, 1080);
	Viewport->ProjectionPolicy.Type = Type;
	if (!Key.IsEmpty())
	{
		Viewport->ProjectionPolicy.Parameters.Add(Key, Value);
	}
	Node.Viewports.Add(Id, Viewport);
	return Viewport;
}

TMap<FString, int32> NdCounts(const TSharedPtr<FJsonObject>& Verified, const TCHAR* Field)
{
	TMap<FString, int32> Out;
	for (const TSharedPtr<FJsonValue>& Row : Verified->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
	}
	return Out;
}
} // namespace

bool FMcpNDisplayConfigTest::RunTest(const FString& Parameters)
{
	UStaticMeshComponent* Screen = NewObject<UStaticMeshComponent>(GetTransientPackage(), TEXT("Screen"));
	Screen->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
	UStaticMeshComponent* Bare = NewObject<UStaticMeshComponent>(GetTransientPackage(), TEXT("Bare"));
	UDisplayClusterCameraComponent* Eye = NewObject<UDisplayClusterCameraComponent>(GetTransientPackage(), TEXT("Eye"));
	const TMap<FString, const UActorComponent*> Components = {{TEXT("Screen"), Screen}, {TEXT("Bare"), Bare}, {TEXT("Eye"), Eye}};

	// A wall of two nodes on one host, side by side, each warping onto the screen mesh.
	UDisplayClusterConfigurationData* Good = UDisplayClusterConfigurationData::CreateNewConfigData();
	Good->Cluster->PrimaryNode.Id = TEXT("Left");
	NdViewport(*NdNode(*Good, TEXT("Left"), TEXT("10.0.0.1"), 0), TEXT("VP_L"), TEXT("Mesh"), TEXT("mesh_component"), TEXT("Screen"))->Camera = TEXT("Eye");
	NdViewport(*NdNode(*Good, TEXT("Right"), TEXT("10.0.0.1"), 1920), TEXT("VP_R"), TEXT("Camera"), TEXT("camera_component"), TEXT("Eye"));
	const TSharedPtr<FJsonObject> Ok = McpNDisplay::Verify(*Good, Components, TEXT("Good"));
	TestEqual(TEXT("a clean wall is ok"), Ok->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestEqual(TEXT("no problems"), Ok->GetArrayField(TEXT("problems")).Num(), 0);
	TestEqual(TEXT("two nodes"), static_cast<int32>(Ok->GetNumberField(TEXT("nodes"))), 2);
	TestEqual(TEXT("two viewports"), static_cast<int32>(Ok->GetNumberField(TEXT("viewports"))), 2);

	// Everything a hand-edited config gets wrong.
	UDisplayClusterConfigurationData* Bad = UDisplayClusterConfigurationData::CreateNewConfigData();
	Bad->Cluster->PrimaryNode.Id = TEXT("Gone");
	Bad->Cluster->PrimaryNode.Ports.ClusterEventsJson = Bad->Cluster->PrimaryNode.Ports.ClusterSync;
	UDisplayClusterConfigurationClusterNode* A = NdNode(*Bad, TEXT("A"), TEXT("10.0.0.1"), 0);
	NdViewport(*A, TEXT("Wide"), TEXT("Mesh"), TEXT("mesh_component"), TEXT("Bare"), 0, 2400);         // outside, bare mesh
	NdViewport(*A, TEXT("Under"), TEXT("simple"), FString(), FString(), 100, 400);                  // overlaps Wide, unknown policy
	NdViewport(*A, TEXT("Ref"), TEXT("Reference"), TEXT("viewport"), TEXT("Nowhere"), 0, 0);       // empty, bad reference
	NdViewport(*A, TEXT("Off"), FString(), FString(), FString(), 0, 100)->bAllowRendering = false;  // no policy, disabled
	NdViewport(*A, TEXT("Warp"), TEXT("MPCDI"), TEXT("file"), TEXT("Calibration/none.mpcdi"), 1500, 100)->Camera = TEXT("Screen");
	NdNode(*Bad, TEXT("B"), TEXT("10.0.0.1"), 1000);  // overlaps A's window, renders nothing
	NdNode(*Bad, TEXT("C"), FString(), 0)->WindowRect.W = 0;
	const TSharedPtr<FJsonObject> Broken = McpNDisplay::Verify(*Bad, Components, TEXT("Bad"));
	const TMap<FString, int32> Problems = NdCounts(Broken, TEXT("problems"));
	const TMap<FString, int32> Notes = NdCounts(Broken, TEXT("notes"));
	TestEqual(TEXT("a broken config has problems"), Broken->GetStringField(TEXT("verdict")), FString(TEXT("problems")));
	TestEqual(TEXT("no_primary"), Problems.FindRef(TEXT("no_primary")), 1);
	TestEqual(TEXT("port_clash"), Problems.FindRef(TEXT("port_clash")), 1);
	TestEqual(TEXT("no_host"), Problems.FindRef(TEXT("no_host")), 1);
	TestEqual(TEXT("empty_window"), Problems.FindRef(TEXT("empty_window")), 1);
	TestEqual(TEXT("window_overlap (A and B; C has no size)"), Problems.FindRef(TEXT("window_overlap")), 1);
	TestEqual(TEXT("empty_viewport"), Problems.FindRef(TEXT("empty_viewport")), 1);
	TestEqual(TEXT("viewport_outside_window"), Problems.FindRef(TEXT("viewport_outside_window")), 1);
	TestEqual(TEXT("viewport_overlap: Wide with Under and Warp; Off is disabled"), Problems.FindRef(TEXT("viewport_overlap")), 2);
	TestEqual(TEXT("no_projection"), Problems.FindRef(TEXT("no_projection")), 1);
	TestEqual(TEXT("unknown_projection"), Problems.FindRef(TEXT("unknown_projection")), 1);
	TestEqual(TEXT("missing_projection_target: bare mesh and bad reference"), Problems.FindRef(TEXT("missing_projection_target")), 2);
	TestEqual(TEXT("missing_view_point"), Problems.FindRef(TEXT("missing_view_point")), 1);
	TestEqual(TEXT("missing_calibration_file"), Problems.FindRef(TEXT("missing_calibration_file")), 1);
	TestEqual(TEXT("idle_node: B and C"), Notes.FindRef(TEXT("idle_node")), 2);
	TestEqual(TEXT("disabled_viewport"), Notes.FindRef(TEXT("disabled_viewport")), 1);

	const TSharedPtr<FJsonObject> Empty = McpNDisplay::Verify(*UDisplayClusterConfigurationData::CreateNewConfigData(), Components, TEXT("Empty"));
	TestEqual(TEXT("no_nodes"), NdCounts(Empty, TEXT("problems")).FindRef(TEXT("no_nodes")), 1);
	return true;
}
#endif
