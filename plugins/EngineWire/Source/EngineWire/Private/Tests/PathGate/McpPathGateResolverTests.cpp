#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonValue.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetResolve.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Properties/McpPropApply.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "MCP/Execute/Guidance/McpAssetNotFoundGuidance.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateRootingTest, "EngineWire.PathGate.Rooting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Rooting is where a handler reads a relative value or a bare name as content: a path-restricted caller's roots inside
// its folder or the engine's own, or is refused with a reason a message names, whether or not anything is there. A
// full path is the gate's to judge.
bool FMcpPathGateRootingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	const FString Theirs = FMcpPathGateFixture::Relative(Fixture.TeamB) + TEXT("/M_Theirs");
	const FString Material = FMcpPathGateFixture::PathOf(Fixture.Make<UMaterial>(Fixture.TeamB, TEXT("M_PathGateRooted")));
	const FString Ours = FMcpPathGateFixture::Relative(Fixture.TeamA) + TEXT("/M_Ours");
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
		EMcpPathRejection Reason = EMcpPathRejection::None;
		TestTrue(TEXT("another team's folder by a relative path"), SanitizeProjectRelativePath(Theirs, &Reason).IsEmpty());
		TestTrue(TEXT("refused as outside the caller's paths"), Reason == EMcpPathRejection::OutsideCallerPaths);
		TestTrue(TEXT("and said so"), McpPathRefusalMessage(TEXT("assetPath"), Theirs).Contains(TEXT("outside the paths this caller may use")));
		TestTrue(TEXT("a bare name roots at /Game, outside the folder"), SanitizeProjectRelativePath(TEXT("SC_Root")).IsEmpty());
		TestEqual(TEXT("its own folder"), SanitizeProjectRelativePath(Ours), Fixture.TeamA + TEXT("/M_Ours"));
		TestEqual(TEXT("the engine's own content"), SanitizeProjectRelativePath(TEXT("Engine/BasicShapes/Cube")), FString(TEXT("/Engine/BasicShapes/Cube")));
		TestEqual(TEXT("a full path is left to the gate"), SanitizeProjectRelativePath(Fixture.TeamB + TEXT("/M_Theirs")), Fixture.TeamB + TEXT("/M_Theirs"));
		// The rooting every handler shares holds the same: their asset or nothing there, neither is rooted.
		TestTrue(TEXT("their folder is not rooted, asset there or not"),
			McpRootedContentPath(Theirs).IsEmpty() && McpRootedContentPath(FMcpPathGateFixture::Relative(Material)).IsEmpty());
		TestEqual(TEXT("its own folder is"), McpRootedContentPath(Ours), Fixture.TeamA + TEXT("/M_Ours"));
		TestEqual(TEXT("the engine's own content is"), McpRootedContentPath(TEXT("Engine/BasicShapes/Cube")), FString(TEXT("/Engine/BasicShapes/Cube")));
		TestEqual(TEXT("a full path is as it was"), McpRootedContentPath(Fixture.TeamB + TEXT("/M_Theirs")), Fixture.TeamB + TEXT("/M_Theirs"));
		TestTrue(TEXT("nor is a canonical path a handler roots"), McpCanonicalizeContentPath(Theirs, true).IsEmpty());
		TestEqual(TEXT("a path read from a project setting is rooted"), McpRootedContentPathUnheld(Theirs), Fixture.TeamB + TEXT("/M_Theirs"));
	}
	TestEqual(TEXT("an unrestricted caller roots it"), SanitizeProjectRelativePath(Theirs), Fixture.TeamB + TEXT("/M_Theirs"));
	TestEqual(TEXT("through the shared rooting too"), McpRootedContentPath(Theirs), Fixture.TeamB + TEXT("/M_Theirs"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateNameResolversTest, "EngineWire.PathGate.NameResolvers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The shared lookups by name pass over another team's Blueprint class, Blueprint, enum and asset as absent, and name
// none of them in a miss; the team whose folder it is, and an unrestricted caller, find them. Native types stay found.
bool FMcpPathGateNameResolversTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	// Names of this run's own, so nothing else loaded in the editor answers a lookup by name in their place.
	const FString Id = Fixture.Root.Right(8);
	const FString BlueprintName = TEXT("BP_PathGateProbe") + Id, ClassName = BlueprintName + TEXT("_C");
	const FString EnumName = TEXT("E_PathGateProbe") + Id, MaterialName = TEXT("M_PathGateProbe") + Id;
	UPackage* Package = CreatePackage(*(Fixture.TeamB + TEXT("/") + BlueprintName));
	Fixture.Packages.Add(Package);
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *BlueprintName, BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	UEnum* Enum = Fixture.Make<UEnum>(Fixture.TeamB, EnumName);
	UMaterial* Material = Fixture.Make<UMaterial>(Fixture.TeamB, MaterialName);
	if (!TestTrue(TEXT("a Blueprint with its class"), Blueprint && Blueprint->GeneratedClass))
	{
		return false;
	}
	Fixture.Keep(Blueprint);
	const FString MaterialPath = FMcpPathGateFixture::PathOf(Material);
	TestTrue(TEXT("the registry lists what was made in memory"), McpAssetExists(MaterialPath));
	const FString RelativeBlueprint = FMcpPathGateFixture::Relative(Fixture.TeamB) + TEXT("/") + BlueprintName;
	const FString Missing = Fixture.TeamA + TEXT("/") + BlueprintName;
	FString Normalized, Error;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
		TestNull(TEXT("their class by name"), ResolveClassByName(ClassName));
		TestNull(TEXT("their class by asset name"), ResolveClassByName(BlueprintName));
		TestNull(TEXT("their class by the quiet lookup"), McpFindTypeQuiet(ClassName));
		TestNull(TEXT("their Blueprint by a relative path"), LoadBlueprintAsset(RelativeBlueprint, Normalized, Error));
		TestFalse(TEXT("a miss in the caller's folder names none of theirs"),
			LoadBlueprintAsset(Missing, Normalized, Error) != nullptr || Error.Contains(TEXT("TeamB")));
		TestFalse(TEXT("nor does a class miss"), McpClassNotFoundMessage(BlueprintName).Contains(TEXT("TeamB")));
		TestNull(TEXT("their enum by name"), McpResolveEnumByName(EnumName));
		TestNull(TEXT("their asset by path"), McpLoadAsset(MaterialPath));
		TestTrue(TEXT("their asset by name"), ResolveAssetPath(MaterialName).IsEmpty());
		TestNotNull(TEXT("a native class still"), ResolveClassByName(TEXT("StaticMeshActor")));
		TestNotNull(TEXT("a native enum still"), McpResolveEnumByName(TEXT("EMovementMode")));
		for (const FString& Near : McpAssetNotFoundGuidance::Nearest(Fixture.TeamA + TEXT("/") + MaterialName.LeftChop(1)))
		{
			TestFalse(TEXT("no near name from their folder"), Near.Contains(TEXT("TeamB")));
		}
	}
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.B);
		TestTrue(TEXT("their own class"), ResolveClassByName(ClassName) == Blueprint->GeneratedClass);
		TestTrue(TEXT("their own Blueprint"), LoadBlueprintAsset(RelativeBlueprint, Normalized, Error) == Blueprint);
		TestTrue(TEXT("their own enum"), McpResolveEnumByName(EnumName) == Enum);
		TestTrue(TEXT("their own asset"), McpLoadAsset(MaterialPath) == Material);
	}
	TestTrue(TEXT("an unrestricted caller finds the class"), McpFindTypeQuiet(ClassName) == Blueprint->GeneratedClass);
	TestTrue(TEXT("and near names anywhere"), McpAssetNotFoundGuidance::Nearest(Fixture.TeamA + TEXT("/") + MaterialName.LeftChop(1)).ContainsByPredicate(
		[](const FString& Near) { return Near.Contains(TEXT("TeamB")); }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGatePropertyReferencesTest, "EngineWire.PathGate.PropertyReferences",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A struct written whole (its JSON fields here, export text the same way) sets the references inside it through the
// engine's importer: one to another team's asset is put back and refused; the engine's own content and the team
// whose asset it is set it.
bool FMcpPathGatePropertyReferencesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	UPhysicalMaterial* Theirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_PathGateProbe"));
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(GetTransientPackage());
	FProperty* Body = UStaticMeshComponent::StaticClass()->FindPropertyByName(TEXT("BodyInstance"));
	const FObjectPropertyBase* Override =
		CastField<FObjectPropertyBase>(FBodyInstance::StaticStruct()->FindPropertyByName(TEXT("PhysMaterialOverride")));
	UPhysicalMaterial* EngineMaterial =
		LoadObject<UPhysicalMaterial>(nullptr, TEXT("/Engine/EngineMaterials/DefaultPhysicalMaterial.DefaultPhysicalMaterial"));
	if (!TestNotNull(TEXT("the component's body instance"), Body) || !TestNotNull(TEXT("its material override"), Override) ||
		!TestNotNull(TEXT("the engine's physical material"), EngineMaterial))
	{
		return false;
	}
	const auto Current = [Override, Component]() { return Override->GetObjectPropertyValue_InContainer(&Component->BodyInstance); };
	TSharedPtr<FJsonObject> Fields = MakeShared<FJsonObject>();
	Fields->SetStringField(TEXT("PhysMaterialOverride"), Theirs->GetPathName());
	const TSharedPtr<FJsonValue> Value = MakeShared<FJsonValueObject>(Fields);
	FString Error;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
		TestFalse(TEXT("a struct naming their asset is refused"), ApplyJsonValueToProperty(Component, Body, Value, Error));
		TestTrue(TEXT("saying why"), Error.Contains(TEXT("outside the paths this caller may use")));
		TestNull(TEXT("and left as it was"), Current());
		TestFalse(TEXT("through the reflection writer too"), McpPropertyReflection::ApplyJsonValueToProperty(Component, Body, Value, Error));
		TestNull(TEXT("left as it was there too"), Current());
		// The engine's own content is every team's to name, as the name resolvers allow it. Named by its fixed path, not
		// by the engine's default, which a project's config may point at its own content.
		TSharedPtr<FJsonObject> EngineFields = MakeShared<FJsonObject>();
		EngineFields->SetStringField(TEXT("PhysMaterialOverride"), EngineMaterial->GetPathName());
		TestTrue(TEXT("the engine's material is set"),
			ApplyJsonValueToProperty(Component, Body, MakeShared<FJsonValueObject>(EngineFields), Error));
		TestTrue(TEXT("to the engine's material"), Current() == EngineMaterial);
	}
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.B);
		TestTrue(TEXT("their own team sets it"), ApplyJsonValueToProperty(Component, Body, Value, Error));
		TestTrue(TEXT("to their asset"), Current() == Theirs);
	}
	Component->MarkAsGarbage();
	return true;
}
#endif
