// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/Reprove/McpReprove.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpReproveTest, "EngineWire.SystemControl.Reprove",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpReproveTest::RunTest(const FString&)
{
	using namespace McpReprove;
	TestEqual(TEXT("every audit has a footprint"), KnownAudits().Num(), 26);
	const FFootprint* Placement = FindFootprint(TEXT("audit_placement"));
	const FFootprint* Niagara = FindFootprint(TEXT("audit_niagara"));
	const FFootprint* Widget = FindFootprint(TEXT("audit_widget"));
	if (!TestNotNull(TEXT("placement"), Placement) || !TestNotNull(TEXT("niagara"), Niagara) || !TestNotNull(TEXT("widget"), Widget))
	{
		return false;
	}
	FReach Reach;
	TSharedPtr<FJsonObject> None = MakeShared<FJsonObject>();
	FChangeSet Moved;
	Moved.Changes.Add({true, TEXT("/Game/Maps/L.L:PersistentLevel.Crate_1"), TEXT("/Script/Engine.StaticMeshActor")});
	TestFalse(TEXT("an actor move touches the placement audit"), Touched(*Placement, None, Moved, Reach).IsEmpty());
	TestTrue(TEXT("an actor move leaves the Niagara audit"), Touched(*Niagara, None, Moved, Reach).IsEmpty());

	// A package under the folder an audit reads touches it; one outside does not. A package the registry does not know
	// (deleted) may have been of the audited class, so it counts.
	TSharedPtr<FJsonObject> FX = MakeShared<FJsonObject>();
	FX->SetStringField(TEXT("path"), TEXT("/Game/McpReproveTest/FX"));
	FChangeSet Inside, Outside;
	Inside.Changes.Add({false, TEXT("/Game/McpReproveTest/FX/NS_Gone"), FString()});
	Outside.Changes.Add({false, TEXT("/Game/McpReproveTest/Other/NS_Gone"), FString()});
	TestFalse(TEXT("a package under its folder touches it"), Touched(*Niagara, FX, Inside, Reach).IsEmpty());
	TestTrue(TEXT("a package outside its folder does not"), Touched(*Niagara, FX, Outside, Reach).IsEmpty());

	// The one asset it judges.
	TSharedPtr<FJsonObject> Subject = MakeShared<FJsonObject>();
	Subject->SetStringField(TEXT("widgetPath"), TEXT("/Game/McpReproveTest/FX/NS_Gone.NS_Gone"));
	TestFalse(TEXT("its subject changed"), Touched(*Widget, Subject, Inside, Reach).IsEmpty());
	TestTrue(TEXT("another asset changed"), Touched(*Widget, Subject, Outside, Reach).IsEmpty());

	// A change whose users are past what the walk follows touches it: an unfollowed user may be under its folder.
	FReach Cut(1);
	const FString Overflow = Touched(*Niagara, FX, Outside, Cut);
	TestTrue(TEXT("a reach cut short touches the audit"), Overflow.Contains(TEXT("more than the 1 followed")));

	// A held caller's changes are followed to the end whatever that limit: an outside material its own mesh uses runs that
	// mesh's audit again, and leaves one that does not use it, with no word of how many others do.
	FChangeSet Held;
	Held.Prefixes = {TEXT("/Engine/BasicShapes")};
	Held.Changes.Add({false, TEXT("/Engine/EngineMaterials/WorldGridMaterial"), FString(), false});
	FollowOwn(Held);
	TSharedPtr<FJsonObject> Uses = MakeShared<FJsonObject>(), Without = MakeShared<FJsonObject>();
	Uses->SetStringField(TEXT("widgetPath"), TEXT("/Engine/BasicShapes/Cube.Cube"));
	Without->SetStringField(TEXT("widgetPath"), TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	TestTrue(TEXT("what its content uses touches it"), Touched(*Widget, Uses, Held, Cut).Contains(TEXT("/Engine/BasicShapes/Cube uses")));
	TestEqual(TEXT("what it does not use leaves it"), Touched(*Widget, Without, Held, Cut), FString());

	// A full journal drops that material's row. The held caller lost none of its own, so its changes are known: the
	// material's is followed all the same, and one its last run already saw leaves the audit.
	using namespace McpChangeJournal;
	FJournalState& State = JournalState();
	const FString Material = Held.Changes[0].Path;
	DroppedFor(Held.Prefixes);
	const uint64 LastRun = State.Seq;
	const FJournalEntry Gone = Touch(PackageEntry(FName(*Material)), JournalModified);
	State.Entries.RemoveAll([&Material](const FJournalEntry& Entry) { return Entry.Path == Material; });
	Reindex(State);
	NoteDropped(MakeArrayView(&Gone, 1));
	FChangeSet Dropped, Seen;
	ChangesSince(LastRun, Dropped, Held.Prefixes);
	ChangesSince(Gone.LastSeq, Seen, Held.Prefixes);
	State.DroppedPackages.Remove(FName(*Material));
	TestFalse(TEXT("another team's dropped row loses a held caller nothing"), Dropped.bLost);
	TestTrue(TEXT("a dropped change to what its content uses touches it"),
		Touched(*Widget, Uses, Dropped, Cut).Contains(TEXT("/Engine/BasicShapes/Cube uses")));
	TestEqual(TEXT("and leaves what does not use it"), Touched(*Widget, Without, Dropped, Cut), FString());
	TestEqual(TEXT("one from before the last run leaves it too"), Touched(*Widget, Uses, Seen, Cut), FString());

	FChangeSet Lost;
	Lost.bLost = true;
	TestFalse(TEXT("lost changes touch everything"), Touched(*Niagara, FX, Lost, Reach).IsEmpty());
	TestFalse(TEXT("a live audit always runs"), Touched(*FindFootprint(TEXT("audit_budgets")), None, FChangeSet(), Reach).IsEmpty());

	// A deferred audit's time runs to its reply, not to the reprove that collects it later.
	const FString StepId = TEXT("McpReproveTest#audit1");
	FMcpResponseCaptureRegistry::Get().Begin(StepId, false);
	FAuditRun Late;
	Late.StartSeconds = FPlatformTime::Seconds() - 1.0;
	FMcpResponseCaptureRegistry::Get().TryCapture(StepId, true, TEXT("done"), MakeShared<FJsonObject>(), FString());
	FPlatformProcess::Sleep(0.25f);
	TestTrue(TEXT("its reply is collected"), Collect(StepId, Late) && Late.bSuccess);
	TestTrue(FString::Printf(TEXT("timed to its reply (%.0f ms)"), Late.Ms), Late.Ms >= 1000.0 && Late.Ms < 1200.0);

	// Findings compare without their timings and whatever order their keys came in.
	TSharedPtr<FJsonObject> A, B;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT("{\"findings\":[{\"actor\":\"X\",\"issue\":\"floating\",\"ms\":3}]}")), A);
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT("{\"findings\":[{\"issue\":\"floating\",\"ms\":9,\"actor\":\"X\"}]}")), B);
	TestEqual(TEXT("the same finding reads the same"), Findings(A), Findings(B));
	// Findings grouped by kind are each read, under their kind.
	TSharedPtr<FJsonObject> G;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT("{\"findings\":{\"broken\":[{\"asset\":\"/Game/M\"}],\"cycles\":[],\"unused\":[{\"asset\":\"/Game/M\"}],\"brokenCount\":1}}")), G);
	const TArray<FString> Grouped = Findings(G);
	TestEqual(TEXT("one row per grouped finding"), Grouped.Num(), 2);
	TestTrue(TEXT("each under its kind"), Grouped.Num() == 2 && Grouped[0].Contains(TEXT("\"kind\":\"broken\"")) && Grouped[1].Contains(TEXT("\"kind\":\"unused\"")));
	return true;
}
#endif
