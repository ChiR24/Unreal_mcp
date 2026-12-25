// Copyright (c) 2025 EngineWire Contributors

#include "Core/Swarm/McpSwarm.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Core/Swarm/McpLeases.h"
#include "Editor.h"
#include "Engine/StaticMeshActor.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSwarmLeaseTest, "EngineWire.Core.Swarm.Leases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSwarmLeaseTest::RunTest(const FString&)
{
	using namespace McpLeases;
	TestTrue(TEXT("a folder covers an asset under it"), Covers(TEXT("/Game/Maps"), TEXT("/Game/Maps/Hub.Hub")));
	TestTrue(TEXT("a write naming a folder reaches a lease inside it"), Covers(TEXT("/Game/Maps/Hub"), TEXT("/Game/Maps/")));
	TestFalse(TEXT("a sibling folder is not covered"), Covers(TEXT("/Game/Maps"), TEXT("/Game/MapsOld/Hub")));
	TestTrue(TEXT("an actor by name, any case"), Covers(TEXT("actor:Gate_Main"), TEXT("actor:gate_main")));
	TestFalse(TEXT("an actor is not a path"), Covers(TEXT("actor:Gate"), TEXT("/Game/Gate")));

	TSharedPtr<FJsonObject> Write;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT(
		"{\"assetPath\":\"/Game/McpSwarmTest/M_Rock\",\"actors\":[{\"actorName\":\"Crate_1\"}],\"actorNames\":[\"Crate_2\"]}")), Write);
	const FNamed Named = NamedBy(Write);
	TestTrue(TEXT("the asset path is read"), Named.Paths.Contains(TEXT("/Game/McpSwarmTest/M_Rock")));
	TestTrue(TEXT("batch and list actors are read"), Named.Actors.Contains(TEXT("Crate_1")) && Named.Actors.Contains(TEXT("Crate_2")));

	FMcpCapabilityPrincipal CallerA, CallerB;
	CallerA.Identity = TEXT("swarm-test-a");
	CallerB.Identity = TEXT("swarm-test-b");
	FLease Mine, Again;
	TArray<FLease> Conflicts;
	TestTrue(TEXT("A takes the folder"), Acquire(TEXT("swarm-test-a"), {TEXT("/Game/McpSwarmTest")}, 60.0, TEXT("test"), Mine, Conflicts));
	TestFalse(TEXT("B cannot take an asset inside it"), Acquire(TEXT("swarm-test-b"), {TEXT("/Game/McpSwarmTest/M_Rock")}, 60.0, FString(), Again, Conflicts));
	TestEqual(TEXT("B is shown A's lease"), Conflicts.Num(), 1);
	TestFalse(TEXT("B's write is refused"), Refusal(CallerB, Write).IsEmpty());
	TestTrue(TEXT("A's own write passes"), Refusal(CallerA, Write).IsEmpty());
	TestTrue(TEXT("A renews in place"), Acquire(TEXT("swarm-test-a"), {TEXT("/Game/McpSwarmTest")}, 60.0, FString(), Again, Conflicts) &&
		List().FilterByPredicate([](const FLease& L) { return L.Holder == TEXT("swarm-test-a"); }).Num() == 1);
	TestEqual(TEXT("A releases"), Release(TEXT("swarm-test-a"), FString()), 1);
	TestTrue(TEXT("then B's write passes"), Refusal(CallerB, Write).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSwarmValuesTest, "EngineWire.Core.Swarm.Values",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSwarmValuesTest::RunTest(const FString&)
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!TestNotNull(TEXT("an editor world"), World))
	{
		return false;
	}
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(FVector(5.0e6, 5.0e6, 0.0), FRotator::ZeroRotator);
	UStaticMeshComponent* Mesh = Actor ? Actor->GetStaticMeshComponent() : nullptr;
	if (!TestNotNull(TEXT("a mesh component"), Mesh))
	{
		return false;
	}
	const McpSwarm::FValues Before = McpSwarm::Snapshot(*Mesh);
	TestTrue(TEXT("its editable values are read"), Before.Contains(TEXT("CastShadow")) && Before.Contains(TEXT("RelativeLocation")));
	Mesh->SetCastShadow(!Mesh->CastShadow);
	Mesh->SetRelativeLocation(FVector(5.0e6, 5.0e6, 300.0));
	TestEqual(TEXT("both changed values are set back"), McpSwarm::Restore(*Mesh, Before), 2);
	TestEqual(TEXT("the shadow is back"), McpSwarm::Snapshot(*Mesh)[TEXT("CastShadow")], Before[TEXT("CastShadow")]);
	TestTrue(TEXT("the place is back"), Mesh->GetRelativeLocation().Equals(FVector(5.0e6, 5.0e6, 0.0)));
	TestEqual(TEXT("nothing left to set"), McpSwarm::Restore(*Mesh, Before), 0);

	// Copy text and paste make the actor again.
	const FString Copy = McpSwarm::CopyText(*Actor);
	TestTrue(TEXT("copy text holds the actor"), Copy.Contains(TEXT("Begin Actor")));
	World->EditorDestroyActor(Actor, true);
	const TArray<AActor*> Pasted = McpSwarm::Paste(Copy);
	TestEqual(TEXT("paste brings one actor back"), Pasted.Num(), 1);
	for (AActor* Each : Pasted)
	{
		World->EditorDestroyActor(Each, true);
	}
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Testing/McpIsolatedTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveSwarmRetry, "EngineWire.Preservation.SwarmRetry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveSwarmRetry::RunTest(const FString&)
{
    using namespace McpSwarm;
    if (!McpRequireIsolatedTest(*this)) return false;
    const FString Agent = TEXT("test-") + FGuid::NewGuid().ToString();
    ON_SCOPE_EXIT { Logs().Remove(Agent); };
    FAgentLog& Log = LogsOf(Agent).Last();
    Log.Branch = TEXT("recovery");
    auto& Removed = Log.Deleted.AddDefaulted_GetRef();
    Removed.Level = TEXT("/Game/NotTheCurrentLevel_") + Agent;
    Removed.CopyText = TEXT("copy for another level");
    int32 Count = 0, Conflicts = 0;
    const auto Result = Rollback(Agent, false, Count, Conflicts);
    TestTrue(TEXT("unapplied deletion is a failure"), Count == 0 && Result->GetNumberField(TEXT("failed")) == 1);
    TestTrue(TEXT("retry information retained"), LogsOf(Agent).ContainsByPredicate([](const FAgentLog& Row) {
        return Row.Branch == TEXT("recovery") && Row.Deleted.Num() == 1 && Row.Deleted[0].CopyText == TEXT("copy for another level");
    }));
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Swarm/McpSwarmShelf.h"
#include "HAL/FileManager.h"
namespace McpSwarm { FString ShelfDirectoryForTest(const FShelf& Shelf); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveShelfGeneration, "EngineWire.Preservation.ShelfGeneration", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveShelfGeneration::RunTest(const FString&)
{
    using namespace McpSwarm;
    if (!McpRequireIsolatedTest(*this)) return false;
    FShelf Saved;
    Saved.Agent = TEXT("preservation"); Saved.Name = FGuid::NewGuid().ToString(); Saved.Level = TEXT("/Temp/Before");
    Saved.Graph = McpSceneCrdt::FReplica(Saved.Name);
    Saved.Graph.Add(TEXT("actor:one")); Saved.Graph.Set(TEXT("actor:one"), TEXT("Count"), TEXT("42"));
    Saved.Copies.Add(TEXT("actor:one"), TEXT("original"));
    auto Saw = BaseAdd(TEXT("actor:two"));
    Saw.Key = TEXT("@add");
    Saved.Graph.Apply(Saw);
    Saw.Kind = McpSceneCrdt::EOp::Move;
    Saw.Stamp.Counter = 1;
    Saw.Key = TEXT("@parent");
    Saw.Parent = TEXT("actor:one");
    Saved.Graph.Apply(Saw);
    Saved.Graph.Add(TEXT("actor:gone"));
    Saved.Graph.Remove(TEXT("actor:gone"));
    Saved.RemovedCopies.Add(TEXT("actor:gone"), TEXT("recoverable original"));
    const FString Dir = ShelfDirectoryForTest(Saved);
    ON_SCOPE_EXIT { DropShelf(Saved.Agent, Saved.Name); };
    if (!TestTrue(TEXT("verified generation persisted"), SaveShelf(Saved))) return false;
    IFileManager::Get().MakeDirectory(*(Dir / TEXT("gen-z-partial")), true);
    FShelf Loaded;
    TestTrue(TEXT("incomplete writer did not replace it"), LoadShelf(Saved.Agent, Saved.Name, Loaded) && Loaded.Level == Saved.Level &&
        Loaded.Copies.FindRef(TEXT("actor:one")) == TEXT("original") && Loaded.Graph.Log().Num() == Saved.Graph.Log().Num());
    TestEqual(TEXT("restore deletion evidence"), Loaded.RemovedCopies.FindRef(TEXT("actor:gone")), FString(TEXT("recoverable original")));
    TestEqual(TEXT("observed move persisted"), Loaded.Graph.ParentOf(TEXT("actor:two")), FString(TEXT("actor:one")));
    Saved.bReadable = false;
    TestFalse(TEXT("rejected write"), SaveShelf(Saved));
    TestTrue(TEXT("rejected write keeps last generation"), LoadShelf(Saved.Agent, Saved.Name, Loaded));
    TArray<FString> Files; IFileManager::Get().FindFilesRecursive(Files, *Dir, TEXT("*.json"), true, false, false);
    for (const FString& File : Files) if (!File.EndsWith(TEXT("branch.json"))) IFileManager::Get().Delete(*File);
    TestFalse(TEXT("lost nodes never read as complete"), LoadShelf(Saved.Agent, Saved.Name, Loaded));
    return true;
}
#endif
