#include "Foundation/BridgeHelpers/Properties/McpPropApply.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonValue.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameMapsSettings.h"
#include "Misc/AutomationTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Slate/SlateBrushAsset.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/ObjectRedirector.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGatePropertyWriteEdgesTest, "EngineWire.PathGate.PropertyWriteEdges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The reference guard on both property writers, where a write leaves a reference without succeeding or without an
// object reference: a struct whose later field fails keeps the fields set before it, and a soft path written as a
// struct (FSoftObjectPath) is stored as names, and a soft path to a redirector in the caller's own folder stands for where
// it points. Another team's content is put back and refused each way; a redirector to the caller's own content is set.
bool FMcpPathGatePropertyWriteEdgesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	UPhysicalMaterial* Theirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_PathGateEdge"));
	UObjectRedirector* ToTheirs = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("R_PathGateEdge"));
	ToTheirs->DestinationObject = Theirs;
	UObjectRedirector* ToOwn = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("R_PathGateEdgeOwn"));
	ToOwn->DestinationObject = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_PathGateEdgeOwn"));
	const auto SoftTo = [](const UObject* Object) { return MakeShared<FJsonValueString>(Object->GetPathName()); };
	USlateBrushAsset* BrushAsset = NewObject<USlateBrushAsset>(GetTransientPackage());
	UGameMapsSettings* Maps = NewObject<UGameMapsSettings>(GetTransientPackage());
	FProperty* Brush = USlateBrushAsset::StaticClass()->FindPropertyByName(TEXT("Brush"));
	FProperty* StartupMap = UGameMapsSettings::StaticClass()->FindPropertyByName(TEXT("EditorStartupMap"));
	if (!TestNotNull(TEXT("the brush asset's brush"), Brush) || !TestNotNull(TEXT("the startup map setting"), StartupMap))
	{
		return false;
	}
	// ResourceObject comes before OutlineSettings in FSlateBrush, and a number is no struct: the converter sets the
	// first and fails on the second.
	TSharedPtr<FJsonObject> Fields = MakeShared<FJsonObject>();
	Fields->SetStringField(TEXT("ResourceObject"), Theirs->GetPathName());
	Fields->SetNumberField(TEXT("OutlineSettings"), 5);
	const TSharedPtr<FJsonValue> HalfWritten = MakeShared<FJsonValueObject>(Fields);
	const TSharedPtr<FJsonValue> SoftPath = MakeShared<FJsonValueString>(Theirs->GetPathName());
	AddExpectedError(TEXT("property OutlineSettings"), EAutomationExpectedErrorFlags::Contains, 0); // the converter says so twice
	const FSoftObjectPath StartupBefore = Maps->EditorStartupMap; // a settings object starts from the project's config
	FString Error;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
		TestFalse(TEXT("a struct write that failed after setting their asset"), ApplyJsonValueToProperty(BrushAsset, Brush, HalfWritten, Error));
		TestTrue(TEXT("names the reference"), Error.Contains(TEXT("outside the paths this caller may use")));
		TestNull(TEXT("and keeps none of it"), BrushAsset->Brush.GetResourceObject());
		TestFalse(TEXT("through the reflection writer too"),
			McpPropertyReflection::ApplyJsonValueToProperty(BrushAsset, Brush, HalfWritten, Error));
		TestNull(TEXT("left as it was there too"), BrushAsset->Brush.GetResourceObject());
		TestFalse(TEXT("a soft path struct naming their asset"), ApplyJsonValueToProperty(Maps, StartupMap, SoftPath, Error));
		TestTrue(TEXT("is put back"), Maps->EditorStartupMap == StartupBefore);
		TestFalse(TEXT("through the reflection writer too"),
			McpPropertyReflection::ApplyJsonValueToProperty(Maps, StartupMap, SoftPath, Error));
		TestTrue(TEXT("put back there too"), Maps->EditorStartupMap == StartupBefore);
		TestFalse(TEXT("a soft path to the caller's redirector to their asset"), ApplyJsonValueToProperty(Maps, StartupMap, SoftTo(ToTheirs), Error));
		TestTrue(TEXT("refused as a redirector"), Error.Contains(TEXT("a redirector to content outside")) && Maps->EditorStartupMap == StartupBefore);
		TestTrue(TEXT("a soft path to the caller's redirector to its own asset"), ApplyJsonValueToProperty(Maps, StartupMap, SoftTo(ToOwn), Error));
		TestEqual(TEXT("is set"), Maps->EditorStartupMap.ToString(), ToOwn->GetPathName());
	}
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.B);
		TestTrue(TEXT("their own team sets the soft path"), ApplyJsonValueToProperty(Maps, StartupMap, SoftPath, Error));
		TestEqual(TEXT("to their asset"), Maps->EditorStartupMap.ToString(), Theirs->GetPathName());
	}
	BrushAsset->MarkAsGarbage();
	Maps->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGatePlayInEditorMapTest, "EngineWire.PathGate.PlayInEditorMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Play In Editor copies a map as UEDPIE_<n>_<Map> beside it: a caller held to that one map reaches its copy's objects,
// another team does not, and a saved package that is only named like a copy is not taken for one.
bool FMcpPathGatePlayInEditorMapTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	UPhysicalMaterial* InCopy = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("UEDPIE_0_L_Arena"));
	UPhysicalMaterial* NamedLikeOne = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("UEDPIE_1_L_Arena"));
	InCopy->GetOutermost()->SetPackageFlags(PKG_PlayInEditor);
	FMcpCapabilityPrincipal MapOnly = Fixture.A;
	MapOnly.AllowedPathPrefixes = {Fixture.TeamA + TEXT("/L_Arena")};
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&MapOnly);
		TestTrue(TEXT("the map's play copy is the map's"), McpCapabilityPrincipal::ActiveRequestPermitsObject(InCopy));
		TestFalse(TEXT("a package only named like one is not"), McpCapabilityPrincipal::ActiveRequestPermitsObject(NamedLikeOne));
	}
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.B);
		TestFalse(TEXT("another team's play copy"), McpCapabilityPrincipal::ActiveRequestPermitsObject(InCopy));
	}
	InCopy->GetOutermost()->ClearPackageFlags(PKG_PlayInEditor);
	return true;
}
#endif
