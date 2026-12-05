// Copyright (c) 2025 EngineWire Contributors

#include "Cloth/McpCloth.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_CLOTH_DATAFLOW
#include "ChaosClothAsset/ClothAsset.h"
#include "Dataflow/DataflowGraph.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowObject.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpClothDataflowTest, "EngineWire.Physics.ClothDataflow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
TMap<FString, int32> CdCounts(const TSharedPtr<FJsonObject>& Verified, const TCHAR* Field)
{
	TMap<FString, int32> Out;
	for (const TSharedPtr<FJsonValue>& Row : Verified->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
	}
	return Out;
}

// A scratch cloth asset with its graph, built on Mesh with the left tenth pinned.
struct FCdBuilt
{
	UDataflow* Graph = NewObject<UDataflow>(GetTransientPackage());
	UChaosClothAsset* Asset = NewObject<UChaosClothAsset>(GetTransientPackage());
	int32 Pinned = 0;
	FString Failed;

	explicit FCdBuilt(const UStaticMesh& Mesh) { Failed = McpCloth::BuildDataflow(*Graph, *Asset, Mesh, 10.0, true, 100.0, Pinned); }
	FDataflowNode* Node(const TCHAR* Name) const { return Graph->GetDataflow()->FindBaseNode(FName(Name)).Get(); }
};
} // namespace

bool FMcpClothDataflowTest::RunTest(const FString& Parameters)
{
	const UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	const UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("the engine's plane"), Plane) || !TestNotNull(TEXT("the engine's cube"), Cube))
	{
		return false;
	}
	const FCdBuilt Made(*Plane);
	TestEqual(TEXT("the graph builds"), Made.Failed, FString());
	TestTrue(TEXT("the left side is pinned"), Made.Pinned > 0);
	const TSharedPtr<FJsonObject> Fresh = McpCloth::VerifyDataflow(*Made.Asset, 20.0);
	TestEqual(TEXT("a made graph passes"), Fresh->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestEqual(TEXT("six nodes"), static_cast<int32>(Fresh->GetNumberField(TEXT("nodes"))), 6);

	// The import pointed at another mesh and not re-evaluated: the asset no longer matches its graph.
	const FCdBuilt Stale(*Plane);
	FDataflowNode* Import = Stale.Node(TEXT("StaticMeshImport"));
	const FProperty* MeshProperty = Import ? Import->TypedScriptStruct()->FindPropertyByName(TEXT("StaticMesh")) : nullptr;
	if (TestNotNull(TEXT("the import's mesh"), MeshProperty))
	{
		MCP_PROPERTY_IMPORT_TEXT(MeshProperty, *Cube->GetPathName(), MeshProperty->ContainerPtrToValuePtr<void>(Import), nullptr, PPF_None);
		TestEqual(TEXT("stale_asset"), CdCounts(McpCloth::VerifyDataflow(*Stale.Asset, 20.0), TEXT("problems")).FindRef(TEXT("stale_asset")), 1);
	}

	// The weight map cut from the default config: the chain above it is dead and the config's input open.
	const FCdBuilt Cut(*Plane);
	FDataflowNode* Map = Cut.Node(TEXT("MaxDistanceMap"));
	FDataflowNode* Config = Cut.Node(TEXT("SimulationDefaultConfig"));
	if (TestNotNull(TEXT("the map"), Map) && TestNotNull(TEXT("the config"), Config))
	{
		Cut.Graph->GetDataflow()->Disconnect(Map->FindOutput(FName(TEXT("Collection"))), Config->FindInput(FName(TEXT("Collection"))));
		const TSharedPtr<FJsonObject> Broken = McpCloth::VerifyDataflow(*Cut.Asset, 20.0);
		TestEqual(TEXT("open_inputs"), CdCounts(Broken, TEXT("problems")).FindRef(TEXT("open_inputs")), 1);
		TestEqual(TEXT("dead_nodes"), CdCounts(Broken, TEXT("notes")).FindRef(TEXT("dead_nodes")), 2);
		TestEqual(TEXT("the graph now builds nothing"), CdCounts(Broken, TEXT("problems")).FindRef(TEXT("empty_output")), 1);
	}
	return true;
}
#endif
