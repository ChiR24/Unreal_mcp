#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Curves/CurveFloat.h"
#include "Editor.h"
#include "Foundation/McpLiveStateRevisions.h"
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
} // namespace McpPathGateLiveRevisions

// Team B adds an asset to the registry, marks its package dirty and selects it. The live revisions Team A reads
// (ue://state/revisions, a reply's liveRevisions, a receipt's) moved with it, and a write Team A pinned to them
// (expectedRevisions) was refused STALE_STATE for another team's work. Now Team A's revisions move only with its own
// content, its pin still holds after Team B's edits, and the editor's own revisions (an owner's) move with both teams'.
bool FMcpPathGateLiveRevisionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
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
	UCurveFloat* Theirs = Edit(Fixture, Fixture.TeamB, TEXT("C_RevisionsTheirs"));
	const FMcpLiveStateRevisionSnapshot OwnAfterTheirs = Revisions.SnapshotFor(Own);
	const FMcpLiveStateRevisionSnapshot EditorAfterTheirs = Revisions.Snapshot();
	TestEqual(TEXT("Team B's edits leave Team A's revisions as they were"), Text(OwnAfterTheirs), Text(OwnBefore));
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
	TestFalse(TEXT("and its earlier pin no longer holds"),
		Revisions.CheckPreconditionsFor(Own, Pinned(OwnBefore), Kind, Expected, Current));
	TestEqual(TEXT("Team B's revisions do not move with Team A's edits"), Text(Revisions.SnapshotFor(TheirPaths)),
		Text(TheirsDeselected));

	Objects->DeselectAll();
	for (UObject* Object : WasSelected)
	{
		Objects->Select(Object);
	}
	Objects->NoteSelectionChanged();
	Theirs->GetOutermost()->SetDirtyFlag(false);
	Mine->GetOutermost()->SetDirtyFlag(false);
	return true;
}
#endif
