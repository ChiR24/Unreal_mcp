#include "Testing/McpIsolatedTest.h"
#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Curves/CurveFloat.h"
#include "Editor.h"
#include "Foundation/McpLiveStateRevisions.h"
#include "MCP/Execute/Results/McpResultTables.h"
#include "Misc/AutomationTest.h"
#include "Selection.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateLiveRevisionsTest, "EngineWire.PathGate.LiveRevisions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateLiveRevisions
{
FString Text(const FMcpLiveStateRevisionSnapshot& Snapshot)
{
	return FString::Printf(TEXT("selection %lld level %lld assetRegistry %lld package %lld"), Snapshot.Selection, Snapshot.Level,
		Snapshot.AssetRegistry, Snapshot.Package);
}

FMcpExpectedRevisions Pinned(const FMcpLiveStateRevisionSnapshot& Snapshot)
{
	return {{EMcpStateKind::Selection, Snapshot.Selection}, {EMcpStateKind::Level, Snapshot.Level},
		{EMcpStateKind::AssetRegistry, Snapshot.AssetRegistry}, {EMcpStateKind::Package, Snapshot.Package}};
}

// A team's asset: listed in the registry, its package marked dirty, then selected, as an editor user or a call would.
UCurveFloat* Edit(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name)
{
	UCurveFloat* Asset = Fixture.Make<UCurveFloat>(Folder, Name);
	Asset->GetOutermost()->SetDirtyFlag(false);
	Asset->MarkPackageDirty();
	USelection* Objects = GEditor->GetSelectedObjects();
	Objects->Select(Asset);
	Objects->NoteSelectionChanged();
	return Asset;
}

// The states query_result says have changed since the result kept under Handle was made.
FString Since(const FString& Handle)
{
	FString Code;
	const TSharedPtr<const McpResultTables::FTable> Table = McpResultTables::Find(Handle, TEXT("reach-test"), Code);
	return Table.IsValid() ? FString::Join(McpResultTables::ChangedSince(*Table), TEXT(" ")) : Code;
}
} // namespace McpPathGateLiveRevisions

// Team B adds an asset to the registry, marks its package dirty and selects it. The live revisions Team A reads
// (ue://state/revisions, a reply's liveRevisions, a receipt's) moved with it, and a write Team A pinned to them
// (expectedRevisions) was refused STALE_STATE for another team's work. A result kept for query_result was stale with it
// too. Now Team A's revisions move only with its own content, its pin still holds and its kept result is not stale after
// Team B's edits, and the editor's own revisions (an owner's) move with both teams'.
bool FMcpPathGateLiveRevisionsTest::RunTest(const FString& Parameters)
{
	if (!McpRequireIsolatedTest(*this)) return false;
	using namespace McpPathGateLiveRevisions;
	if (!GEditor)
	{
		AddError(TEXT("No editor: the live revisions cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	FMcpLiveStateRevisions& Revisions = FMcpLiveStateRevisions::Get();
	const TArray<FString>& Own = Fixture.A.AllowedPathPrefixes;
	USelection* Objects = GEditor->GetSelectedObjects();
	TArray<UObject*> WasSelected;
	Objects->GetSelectedObjects(WasSelected);
	Objects->DeselectAll();
	Objects->NoteSelectionChanged();

	const TArray<FString>& TheirPaths = Fixture.B.AllowedPathPrefixes;
	const FMcpLiveStateRevisionSnapshot OwnBefore = Revisions.SnapshotFor(Own);
	const FMcpLiveStateRevisionSnapshot TheirsBefore = Revisions.SnapshotFor(TheirPaths);
	const FMcpLiveStateRevisionSnapshot EditorBefore = Revisions.Snapshot();
	const auto Kept = [](const TCHAR* Handle, const TArray<FString>& Prefixes)
	{
		return McpResultTables::Keep(Handle, TEXT("reach-test"), TEXT("asset.list"), TEXT("assets"), nullptr, {}, 0, Prefixes);
	};
	TestTrue(TEXT("a result is kept for Team A and one for an owner"), Kept(TEXT("reach-test-a"), Own) && Kept(TEXT("reach-test-owner"), {}));
	UCurveFloat* Theirs = Edit(Fixture, Fixture.TeamB, TEXT("C_RevisionsTheirs"));
	const FMcpLiveStateRevisionSnapshot OwnAfterTheirs = Revisions.SnapshotFor(Own);
	const FMcpLiveStateRevisionSnapshot EditorAfterTheirs = Revisions.Snapshot();
	TestEqual(TEXT("Team B's edits leave Team A's revisions as they were"), Text(OwnAfterTheirs), Text(OwnBefore));
	TestEqual(TEXT("and Team A's kept result as fresh as it was"), Since(TEXT("reach-test-a")), FString());
	TestTrue(TEXT("an owner's is stale"), Since(TEXT("reach-test-owner")).Contains(TEXT("package")));
	TestTrue(TEXT("while the editor's selection moved"), EditorAfterTheirs.Selection > EditorBefore.Selection);
	TestTrue(TEXT("and its asset registry"), EditorAfterTheirs.AssetRegistry > EditorBefore.AssetRegistry);
	TestTrue(TEXT("and its dirty packages"), EditorAfterTheirs.Package > EditorBefore.Package);
	const FMcpLiveStateRevisionSnapshot TheirsAfter = Revisions.SnapshotFor(TheirPaths);
	TestTrue(TEXT("as Team B's own did"), TheirsAfter.Selection > TheirsBefore.Selection &&
		TheirsAfter.AssetRegistry > TheirsBefore.AssetRegistry && TheirsAfter.Package > TheirsBefore.Package);

	EMcpStateKind Kind = EMcpStateKind::Selection;
	int64 Expected = 0;
	int64 Current = 0;
	TestTrue(TEXT("a write Team A pinned before Team B's edits still runs"),
		Revisions.CheckPreconditionsFor(Own, Pinned(OwnBefore), Kind, Expected, Current));
	TestFalse(TEXT("one pinned to the editor's revisions is refused"),
		Revisions.CheckPreconditionsFor(TArray<FString>(), Pinned(EditorBefore), Kind, Expected, Current));

	// Team B selects nothing more of its own: deselecting its asset is its change alone too.
	Objects->Deselect(Theirs);
	Objects->NoteSelectionChanged();
	TestEqual(TEXT("nor does Team B's selection going"), Revisions.SnapshotFor(Own).Selection, OwnBefore.Selection);
	const FMcpLiveStateRevisionSnapshot TheirsDeselected = Revisions.SnapshotFor(TheirPaths);

	// Team A's own asset moves each of Team A's revisions, and its earlier pin is now stale.
	UCurveFloat* Mine = Edit(Fixture, Fixture.TeamA, TEXT("C_RevisionsMine"));
	const FMcpLiveStateRevisionSnapshot OwnAfterMine = Revisions.SnapshotFor(Own);
	TestTrue(TEXT("Team A's selection moves with its own asset"), OwnAfterMine.Selection > OwnBefore.Selection);
	TestTrue(TEXT("its asset registry"), OwnAfterMine.AssetRegistry > OwnBefore.AssetRegistry);
	TestTrue(TEXT("its dirty packages"), OwnAfterMine.Package > OwnBefore.Package);
	TestTrue(TEXT("its kept result is stale by it"), Since(TEXT("reach-test-a")).Contains(TEXT("package")));
	TestFalse(TEXT("and its earlier pin no longer holds"),
		Revisions.CheckPreconditionsFor(Own, Pinned(OwnBefore), Kind, Expected, Current));
	TestEqual(TEXT("Team B's revisions do not move with Team A's edits"), Text(Revisions.SnapshotFor(TheirPaths)),
		Text(TheirsDeselected));

	// A caller's revisions may first be read off the game thread (a resource read, a receipt): the next change of its
	// selection counts for it all the same, so a pin taken there is stale after it.
	const TArray<FString> Fresh = {Mine->GetOutermost()->GetName()};
	const FMcpLiveStateRevisionSnapshot First = Async(EAsyncExecution::Thread, [&Revisions, &Fresh]() { return Revisions.SnapshotFor(Fresh); }).Get();
	Objects->Deselect(Mine);
	Objects->NoteSelectionChanged();
	TestTrue(TEXT("a selection change right after a first read elsewhere counts"), Revisions.SnapshotFor(Fresh).Selection > First.Selection);
	TestFalse(TEXT("and the pin taken there no longer holds"),
		Revisions.CheckPreconditionsFor(Fresh, Pinned(First), Kind, Expected, Current));

	// A token's paths change while its caller keeps a pin: read under both folders, it is stale once the caller is held to
	// one of them alone, whether or not anything changed there.
	const TArray<FString> Wide = {Fixture.TeamA, Fixture.TeamB, Mine->GetOutermost()->GetName()};
	const TArray<FString> Narrow = {Fixture.TeamA, Mine->GetOutermost()->GetName()};
	const FMcpLiveStateRevisionSnapshot UnderBoth = Revisions.SnapshotFor(Wide);
	TestTrue(TEXT("a pin holds while the caller's paths are the ones it was read under"),
		Revisions.CheckPreconditionsFor(Wide, Pinned(UnderBoth), Kind, Expected, Current));
	TestFalse(TEXT("and not once they are others, first read then"),
		Revisions.CheckPreconditionsFor(Narrow, Pinned(UnderBoth), Kind, Expected, Current));
	// Nor do the starts say how many sets there are: sets first read one after another do not start one range apart.
	int32 Neighbours = 0;
	int64 Last = 0;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const int64 Start = Revisions.SnapshotFor({FString::Printf(TEXT("%s/Start%d"), *Fixture.TeamA, Index)}).Package;
		Neighbours += Start - Last == int64(1) << 32 ? 1 : 0;
		Last = Start;
	}
	TestTrue(TEXT("a set's start does not follow from the one before it"), Neighbours < 3);
	TestFalse(TEXT("nor does a pin of the whole editor's"), Revisions.CheckPreconditionsFor(Narrow, Pinned(Revisions.Snapshot()), Kind, Expected, Current));

	Objects->DeselectAll();
	for (UObject* Object : WasSelected)
	{
		Objects->Select(Object);
	}
	Objects->NoteSelectionChanged();
	McpResultTables::Reset();
	Theirs->GetOutermost()->SetDirtyFlag(false);
	Mine->GetOutermost()->SetDirtyFlag(false);
	return true;
}
#endif
