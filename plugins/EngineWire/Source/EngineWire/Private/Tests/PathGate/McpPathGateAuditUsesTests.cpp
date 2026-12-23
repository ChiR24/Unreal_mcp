#include "Domains/AssetWorkflow/Audit/McpAssetAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateAuditUsesTest, "EngineWire.PathGate.AuditUses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateAuditUsesTest
{
// A level of Folder's team: a world of its own in a package there that is never saved.
UWorld* MakeLevel(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	if (!Package)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	return UWorld::CreateWorld(EWorldType::Editor, false, FName(Name), Package, true);
}

// A Blueprint of Parent in a package of its own under Folder, kept by the fixture.
UBlueprint* MakeBlueprint(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name, UClass* Parent)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	UBlueprint* Blueprint = Package && Parent ? FKismetEditorUtilities::CreateBlueprint(Parent, Package, Name, BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()) : nullptr;
	if (Package)
	{
		Fixture.Packages.Add(Package);
	}
	if (Blueprint)
	{
		Fixture.Keep(Blueprint);
	}
	return Blueprint;
}

// An actor of Class placed in World under Label.
AActor* Place(UWorld& World, UClass* Class, const TCHAR* Label)
{
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(World.PersistentLevel, Class, Label);
	Params.ObjectFlags = RF_Transient;
	AActor* Actor = World.SpawnActor<AActor>(Class, FTransform::Identity, Params);
	if (Actor)
	{
		Actor->SetActorLabel(Label);
	}
	return Actor;
}

// Facts as sorted lines, name(arg,...), so two takes compare whole.
TArray<FString> Lines(const TArray<McpDatalog::FAtomText>& Facts)
{
	TArray<FString> Out;
	for (const McpDatalog::FAtomText& Fact : Facts)
	{
		Out.Add(Fact.Name + TEXT("(") + FString::Join(Fact.Args, TEXT(",")) + TEXT(")"));
	}
	Out.Sort();
	return Out;
}

// The level's facts as Caller takes them (null: the owner).
TArray<FString> LevelOf(UWorld* World, const FMcpCapabilityPrincipal* Caller)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	TArray<McpDatalog::FAtomText> Facts;
	McpAssetAudit::LevelFacts(World, Facts);
	return Lines(Facts);
}

// One package's facts as Caller takes them (null: the owner).
TArray<FString> FactsOfPackage(const FString& Package, const FString& Root, const FMcpCapabilityPrincipal* Caller)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	McpAssetAudit::FScope Audited;
	Audited.Paths = {Root};
	TArray<McpDatalog::FAtomText> Facts;
	TArray<FName> Targets;
	McpAssetAudit::PackageFacts(Registry, FName(*Package), Audited, Facts, Targets);
	return Lines(Facts);
}

// Whether any of Taken (facts as Lines gives them) names Text.
bool AnyNames(const TArray<FString>& Taken, const FString& Text)
{
	return Taken.ContainsByPredicate([&Text](const FString& Line) { return Line.Contains(Text); });
}
} // namespace McpPathGateAuditUsesTest

// What Team A's audit facts say of Team B's content that its own level and assets use. No fact names a package of
// another team's for a caller held to paths: its level's actors that use Team B's mesh, material or Blueprint give no
// uses fact of them, the one placed from Team B's Blueprint is told by the native class above it, and its own Blueprint
// made from Team B's gives no parent fact; when Team B gives its mesh another material, Team A's level facts stay as they
// were. Its own mesh is still a uses fact. The owner, held to no paths, is told of every one, and of the new material.
bool FMcpPathGateAuditUsesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateAuditUsesTest;
	FMcpPathGateFixture Fixture;
	UMaterial* TheirMaterial = Fixture.Make<UMaterial>(Fixture.TeamB, TEXT("M_AuditUsesFirst"));
	UMaterial* Swapped = Fixture.Make<UMaterial>(Fixture.TeamB, TEXT("M_AuditUsesSwapped"));
	UStaticMesh* TheirMesh = Fixture.Make<UStaticMesh>(Fixture.TeamB, TEXT("SM_AuditUsesTheirs"));
	UStaticMesh* OurMesh = Fixture.Make<UStaticMesh>(Fixture.TeamA, TEXT("SM_AuditUsesOurs"));
	TheirMesh->GetStaticMaterials().Add(FStaticMaterial(TheirMaterial));
	UBlueprint* TheirBlueprint = MakeBlueprint(Fixture, Fixture.TeamB, TEXT("BP_AuditUsesTheirs"), AActor::StaticClass());
	UBlueprint* FromTheirs = MakeBlueprint(Fixture, Fixture.TeamA, TEXT("BP_AuditUsesFromTheirs"),
		TheirBlueprint ? TheirBlueprint->GeneratedClass.Get() : nullptr);
	UWorld* Level = MakeLevel(Fixture, Fixture.TeamA, TEXT("L_AuditUses"));
	ON_SCOPE_EXIT
	{
		if (Level)
		{
			Level->DestroyWorld(false); // before the fixture lets go of the Blueprint its actor was placed from
		}
	};
	if (!TestTrue(TEXT("Team B's Blueprint, Team A's made from it, and Team A's level"), TheirBlueprint && FromTheirs && Level))
	{
		return false;
	}
	AStaticMeshActor* UsesTheirs = Cast<AStaticMeshActor>(Place(*Level, AStaticMeshActor::StaticClass(), TEXT("AuditUsesTheirs")));
	AStaticMeshActor* UsesOurs = Cast<AStaticMeshActor>(Place(*Level, AStaticMeshActor::StaticClass(), TEXT("AuditUsesOurs")));
	AActor* Placed = Place(*Level, TheirBlueprint->GeneratedClass, TEXT("AuditUsesPlaced"));
	if (!TestTrue(TEXT("three actors in Team A's level"), UsesTheirs && UsesOurs && Placed))
	{
		return false;
	}
	UsesTheirs->GetStaticMeshComponent()->SetStaticMesh(TheirMesh);
	UsesOurs->GetStaticMeshComponent()->SetStaticMesh(OurMesh);
	const FString OurMeshName = FMcpPathGateFixture::PathOf(OurMesh);

	// Team A's level facts: its actors and its own mesh, nothing of Team B's.
	const TArray<FString> Before = LevelOf(Level, &Fixture.A);
	TestTrue(TEXT("Team A's actor using its own mesh is a uses fact"), Before.Contains(FString::Printf(TEXT("uses(AuditUsesOurs,%s)"), *OurMeshName)));
	TestFalse(TEXT("no level fact of Team A's names Team B's mesh, material or Blueprint"), AnyNames(Before, Fixture.TeamB));
	TestTrue(TEXT("the actor placed from Team B's Blueprint is told by the native class above it"), Before.Contains(FString(TEXT("actor(AuditUsesPlaced,Actor)"))));
	TestFalse(TEXT("never by that Blueprint's class"), AnyNames(Before, TEXT("BP_AuditUsesTheirs")));
	const TArray<FString> Owner = LevelOf(Level, nullptr);
	TestTrue(TEXT("the owner's level facts name Team B's mesh"), Owner.Contains(FString::Printf(TEXT("uses(AuditUsesTheirs,%s)"), *FMcpPathGateFixture::PathOf(TheirMesh))));
	TestTrue(TEXT("its material"), Owner.Contains(FString::Printf(TEXT("uses(AuditUsesTheirs,%s)"), *FMcpPathGateFixture::PathOf(TheirMaterial))));
	TestTrue(TEXT("and its Blueprint"), Owner.Contains(FString::Printf(TEXT("uses(AuditUsesPlaced,%s)"), *FMcpPathGateFixture::PathOf(TheirBlueprint))));

	// Team B gives its mesh another material: Team A's actor draws with it, and Team A's level facts do not move.
	TheirMesh->GetStaticMaterials()[0].MaterialInterface = Swapped;
	TestTrue(TEXT("after Team B changed its mesh, Team A's level facts are what they were"), LevelOf(Level, &Fixture.A) == Before);
	TestTrue(TEXT("while the owner's name the new material"),
		LevelOf(Level, nullptr).Contains(FString::Printf(TEXT("uses(AuditUsesTheirs,%s)"), *FMcpPathGateFixture::PathOf(Swapped))));

	// Team A's Blueprint made from Team B's: its own facts, with no parent fact naming Team B's class.
	const FString FromTheirsName = FMcpPathGateFixture::PathOf(FromTheirs);
	const TArray<FString> Own = FactsOfPackage(FromTheirsName, Fixture.Root, &Fixture.A);
	TestTrue(TEXT("Team A's Blueprint made from Team B's has its facts"), Own.Contains(FString::Printf(TEXT("exists(%s)"), *FromTheirsName)));
	TestFalse(TEXT("none naming Team B's Blueprint, its parent"), AnyNames(Own, Fixture.TeamB));
	TestTrue(TEXT("the owner's give that parent"), AnyNames(FactsOfPackage(FromTheirsName, Fixture.Root, nullptr), FString::Printf(TEXT("parent(%s,%s"),
		*FromTheirsName, *FMcpPathGateFixture::PathOf(TheirBlueprint))));
	return true;
}
#endif
