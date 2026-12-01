// Copyright (c) 2025 EngineWire Contributors

#include "Destruction/McpDestruction.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_DESTRUCTION
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "GeometryCollection/Facades/CollectionAnchoringFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionClusteringUtility.h"
#include "GeometryCollection/GeometryCollectionEngineConversion.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDestructionReadTest, "EngineWire.Physics.Destruction",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDestructionReadTest::RunTest(const FString& Parameters)
{
	// Three metre cubes from the engine's own mesh: Base anchored, Top resting on it, Beam floating apart.
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("the engine cube loads"), Cube))
	{
		return false;
	}
	UGeometryCollection* Asset = NewObject<UGeometryCollection>(GetTransientPackage());
	const TSharedPtr<FGeometryCollection, ESPMode::ThreadSafe> Collection = Asset->GetGeometryCollection();
	const TCHAR* Names[] = {TEXT("Base"), TEXT("Top"), TEXT("Beam")};
	const FVector Places[] = {FVector(0, 0, 50), FVector(0, 0, 150), FVector(500, 0, 500)};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FGeometryCollectionEngineConversion::AppendStaticMesh(Cube, TArray<UMaterialInterface*>{Cube->GetMaterial(0)}, FTransform(Places[Index]), Asset, false, false, false, false);
		Collection->BoneName[Index] = Names[Index];
	}
	Asset->InitializeMaterials(false);
	McpDestruction::ClusterUnderNewRoot(*Collection, TEXT("Root"));
	Chaos::Facades::FCollectionAnchoringFacade Anchoring(*Collection);
	Anchoring.AddAnchoredAttribute();
	Anchoring.SetAnchored(0, true);

	McpDestruction::FModel Model;
	FString Error;
	if (!TestTrue(TEXT("the collection reads"), McpDestruction::Read(*Asset, nullptr, 5.0, Model, Error)))
	{
		AddError(Error);
		return false;
	}
	const int32 Base = Model.Find(TEXT("Base")), Top = Model.Find(TEXT("Top")), Beam = Model.Find(TEXT("Beam"));
	TestEqual(TEXT("three pieces, the root cluster is not one"), Model.Pieces.Num(), 3);
	TestTrue(TEXT("pieces are found by name"), Base != INDEX_NONE && Top != INDEX_NONE && Beam != INDEX_NONE);
	if (Base == INDEX_NONE || Top == INDEX_NONE || Beam == INDEX_NONE)
	{
		return false;
	}
	TestEqual(TEXT("one contact: Base and Top touch, Beam touches nothing"), Model.Contacts.Num(), 1);
	TestTrue(TEXT("the shared face has an area"), Model.ContactArea.Num() == 1 && Model.ContactArea[0] > 1000.0);
	TestTrue(TEXT("Base is anchored"), Model.Pieces[Base].bAnchored);
	TestFalse(TEXT("Top is not"), Model.Pieces[Top].bAnchored);
	TestEqual(TEXT("a cubic metre at the default 2500 kg/m3"), Model.Pieces[Top].Mass, 2500.0, 1.0);

	const McpSupportGraph::FSupport Whole = McpSupportGraph::Analyse(McpDestruction::Graph(Model));
	TestTrue(TEXT("the floating beam is unsupported"), Whole.Unsupported.Num() == 1 && Whole.Unsupported[0] == Beam);
	TestTrue(TEXT("Base holds Top"), Whole.Bearing.Num() == 1 && Whole.Bearing[0].Piece == Base && FMath::IsNearlyEqual(Whole.Bearing[0].HeldMass, 2500.0, 1.0));
	const McpSupportGraph::FSupport WithoutBase = McpSupportGraph::Analyse(McpDestruction::Graph(Model, Base));
	TestTrue(TEXT("without Base, Top falls too"), WithoutBase.Unsupported.Contains(Top) && WithoutBase.Unsupported.Contains(Beam));

	const TSharedPtr<FJsonObject> Verdict = McpDestruction::Verify(Model, 5);
	TestEqual(TEXT("verify finds a problem"), Verdict->GetStringField(TEXT("verdict")), FString(TEXT("problems")));
	bool bUnsupported = false;
	for (const TSharedPtr<FJsonValue>& Problem : Verdict->GetArrayField(TEXT("problems")))
	{
		bUnsupported |= Problem->AsObject()->GetStringField(TEXT("check")) == TEXT("unsupported");
	}
	TestTrue(TEXT("and it is the unsupported beam"), bUnsupported);
	return true;
}
#endif
