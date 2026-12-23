#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Domains/Level/Lifecycle/McpLevelMapCheckReach.h"
#include "Editor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateMapCheckTest, "EngineWire.PathGate.MapCheck",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateMapCheck
{
// manage_level run_map_check as Caller (null: the owner), its reply as the handler sent it.
FMcpCapturedResponse Check(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Id)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), TEXT("run_map_check"));
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, Id, &Body]() { Bridge.RunHandlerInProcess(Id, TEXT("manage_level"), Body, nullptr); }, false);
}

// The reply whole: its code, message and every field, as one string to compare.
FString Whole(const FMcpCapturedResponse& Reply)
{
	FString Out = Reply.ErrorCode + TEXT("\n") + Reply.Message + TEXT("\n");
	if (Reply.Result.IsValid())
	{
		FString Json; // the writer replaces what its string held
		FJsonSerializer::Serialize(Reply.Result.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
		Out += Json;
	}
	return Out;
}

double Warnings(const FMcpCapturedResponse& Reply)
{
	double Value = -1;
	return Reply.Result.IsValid() && Reply.Result->TryGetNumberField(TEXT("warningCount"), Value) ? Value : -1;
}

// A level of Folder's team, never saved, holding Count static mesh actors with no mesh (each a Map Check warning), named
// Name and a number.
UWorld* LevelWithMeshless(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Level, const TCHAR* Name, int32 Count)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Level);
	UWorld* World = Package ? UWorld::CreateWorld(EWorldType::Editor, false, FName(Level), Package, true) : nullptr;
	if (!World)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FActorSpawnParameters Params;
		Params.Name = MakeUniqueObjectName(World->PersistentLevel, AStaticMeshActor::StaticClass(), FName(Name));
		if (AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, Params))
		{
			Actor->SetActorLabel(FString::Printf(TEXT("%s_%d"), Name, Index));
		}
	}
	Package->SetDirtyFlag(false);
	return World;
}

// Count cubes named Name and a number, all in one place away from the open level's content: the same place, rotation,
// mesh and scale, which Map Check warns of on each cube for each other one its overlap there finds.
void PlaceCubes(UWorld& World, const TCHAR* Name, int32 Count)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	for (int32 Index = 0; Cube && Index < Count; ++Index)
	{
		FActorSpawnParameters Params;
		Params.Name = MakeUniqueObjectName(World.PersistentLevel, AStaticMeshActor::StaticClass(), FName(Name));
		AStaticMeshActor* Actor = World.SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(FVector(48213.0, -31877.0, 9120.0)), Params);
		if (Actor)
		{
			Actor->SetActorLabel(FString::Printf(TEXT("%s_%d"), Name, Index));
			Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
		}
	}
	World.GetOutermost()->SetDirtyFlag(false);
}
} // namespace McpPathGateMapCheck

// Team A's level holds one static mesh actor with no mesh and two cubes in one place; Team B's levels hold one and two
// meshless actors and a cube in that place, each streamed into the open level in turn. Map Check runs over every actor of
// the world, and run_map_check listed and counted each message, so Team A was told how many of Team B's actors the check
// flagged (warningCount, the counts in its message, the messages the log's filters hid) and, on its own cubes, the name
// of each of Team B's in the same place. Now Team A's reply is the same with 0, 1 or 2 of Team B's levels streamed in,
// lists its own actor's warning and its cubes' warnings of each other, and names nothing of Team B's; the owner's still
// counts and names them.
bool FMcpPathGateMapCheckTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateMapCheck;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	if (!Bridge || !Open || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No editor subsystem or editor level, or Play runs; the Map Check counts cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Own = Fixture.A;
	Own.AllowedPathPrefixes = {Open->GetOutermost()->GetName(), Fixture.TeamA}; // the open map alone, not its folder
	UWorld* Ours = LevelWithMeshless(Fixture, Fixture.TeamA, TEXT("L_MapCheckOurs"), TEXT("MapCheckOwn"), 1);
	UWorld* TheirsOne = LevelWithMeshless(Fixture, Fixture.TeamB, TEXT("L_MapCheckTheirsOne"), TEXT("MapCheckTheirs"), 1);
	UWorld* TheirsTwo = LevelWithMeshless(Fixture, Fixture.TeamB, TEXT("L_MapCheckTheirsTwo"), TEXT("MapCheckTheirs"), 2);
	const TArray<UWorld*> Levels = {Ours, TheirsOne, TheirsTwo};
	if (!TestFalse(TEXT("a level of each team's"), Levels.Contains(nullptr)))
	{
		for (UWorld* Level : Levels)
		{
			if (Level) Level->DestroyWorld(false);
		}
		return false;
	}
	PlaceCubes(*Ours, TEXT("MapCheckOwnCube"), 2);
	PlaceCubes(*TheirsOne, TEXT("MapCheckTheirsCube"), 1);
	PlaceCubes(*TheirsTwo, TEXT("MapCheckTheirsCube"), 1);
	McpPathGateStreamIn(*Open, *Ours);
	const FMcpCapturedResponse None = Check(*Bridge, &Own, TEXT("path-gate-map-check-none"));
	const FMcpCapturedResponse OwnerNone = Check(*Bridge, nullptr, TEXT("path-gate-map-check-owner-none"));
	McpPathGateStreamIn(*Open, *TheirsOne);
	const FMcpCapturedResponse One = Check(*Bridge, &Own, TEXT("path-gate-map-check-one"));
	McpPathGateStreamIn(*Open, *TheirsTwo);
	const FMcpCapturedResponse Two = Check(*Bridge, &Own, TEXT("path-gate-map-check-two"));
	const FMcpCapturedResponse OwnerTwo = Check(*Bridge, nullptr, TEXT("path-gate-map-check-owner-two"));
	// The log's listing leaves out the severities its filters hide, and so do the messages worked out again: Team A's cubes'
	// warnings of each other are given where the listing holds a warning, not where it holds only an error.
	TArray<AActor*> OwnActors;
	for (AActor* Actor : Ours->PersistentLevel->Actors)
	{
		OwnActors.Add(Actor);
	}
	const auto WorkedOutBeside = [&Own, &OwnActors](EMessageSeverity::Type Severity)
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Own);
		const TArray<TSharedRef<FTokenizedMessage>> Listed = {FTokenizedMessage::Create(Severity)};
		return McpMapCheckReach::OwnWorldWide(OwnActors, nullptr, Listed).Num();
	};
	TestEqual(TEXT("the cubes' warnings are given beside a listed warning"), WorkedOutBeside(EMessageSeverity::Warning), 2);
	TestEqual(TEXT("and stay hidden where no warning is listed"), WorkedOutBeside(EMessageSeverity::Error), 0);
	for (UWorld* Level : Levels)
	{
		McpPathGateStreamOut(*Open, *Level);
	}

	TestTrue(TEXT("Map Check answers Team A"), None.bCaptured && None.bSuccess);
	TestTrue(TEXT("with its own actor's warning"), Whole(None).Contains(TEXT("MapCheckOwn")));
	TestEqual(TEXT("the same with one of Team B's levels streamed in"), Whole(One), Whole(None));
	TestEqual(TEXT("and with two"), Whole(Two), Whole(None));
	TestFalse(TEXT("naming nothing of Team B's"), Whole(Two).Contains(TEXT("MapCheckTheirs")) || Whole(Two).Contains(TEXT("TeamB")));
	TestTrue(TEXT("and its two cubes in one place, each of the other"), Whole(None).Contains(TEXT("is in the same location as MapCheckOwnCube")));
	TestTrue(TEXT("the owner counts Team B's warnings"), Warnings(OwnerNone) >= 0 && Warnings(OwnerTwo) >= Warnings(OwnerNone) + 3);
	TestTrue(TEXT("Team B's cubes stand where Team A's do for the owner's check"),
		Whole(OwnerTwo).Contains(TEXT("is in the same location as MapCheckTheirsCube")));

	for (UWorld* Level : Levels)
	{
		Level->DestroyWorld(false);
	}
	return true;
}
#endif
