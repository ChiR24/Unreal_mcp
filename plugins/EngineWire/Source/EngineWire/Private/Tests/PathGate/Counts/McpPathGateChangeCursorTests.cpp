#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/SystemControl/Reprove/McpReprove.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "MCP/Resources/McpResourceCatalog.h"
#include "MCP/Resources/McpResourceReadContent.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateChangeCursorTest, "EngineWire.PathGate.ChangeCursor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateChangeCursor
{
// inspect changes_since as Caller (null: the owner), after Since (empty: the latest changes).
FMcpCapturedResponse Since(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const FString& Since, const FString& Id)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), TEXT("changes_since"));
	if (!Since.IsEmpty())
	{
		Body->SetStringField(TEXT("since"), Since);
	}
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, &Id, &Body]() { Bridge.RunHandlerInProcess(Id, TEXT("inspect"), Body, nullptr); }, false);
}

FString Cursor(const FMcpCapturedResponse& Reply)
{
	FString Out;
	return Reply.Result.IsValid() && Reply.Result->TryGetStringField(TEXT("cursor"), Out) ? Out : FString();
}

FString Listed(const FMcpCapturedResponse& Reply)
{
	FString Out;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("changes"), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Row : *Rows)
		{
			FString Path;
			Row->AsObject()->TryGetStringField(TEXT("path"), Path);
			Out += Path + TEXT(";");
		}
	}
	return Out;
}

// Package's journal row changed by one call of Caller's, as an edit through this server is.
uint64 Change(const FMcpCapabilityPrincipal& Caller, const FString& Package)
{
	using namespace McpChangeJournal;
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
	BeginRequest(TEXT("path-gate-change-cursor-edit"), TEXT("manage_asset edit"));
	const uint64 Seq = Touch(PackageEntry(FName(*Package)), JournalModified).LastSeq;
	EndRequest();
	return Seq;
}

// ue://changes as a session held to Prefixes reads it: its cursor and revision.
FString Resource(const TArray<FString>& Prefixes)
{
	const McpResourceRead::FReadBody Body =
		McpResourceRead::BuildReadBody(McpResourceCatalog::ChangesUri(), McpInitialResourceRevision, Prefixes);
	TSharedPtr<FJsonObject> Root;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Body.Text), Root);
	const TSharedPtr<FJsonObject>* Data = nullptr;
	FString Cursor;
	if (Root.IsValid() && Root->TryGetObjectField(TEXT("data"), Data))
	{
		(*Data)->TryGetStringField(TEXT("cursor"), Cursor);
	}
	return FString::Printf(TEXT("%s revision %lld"), *Cursor, Body.Revision);
}
} // namespace McpPathGateChangeCursor

// Team B changes its own package three times. The journal's change number counts every caller's changes, so the cursor
// Team A got from changes_since, ue://changes (its cursor and revision) and the updates it heard moved with each of Team
// B's changes and told it how many there were; and Team A could hand changes_since a number of its own to learn how far
// the journal had gone. Now Team A's cursor is sealed and stays as it was until a change of its own, ue://changes reads
// the same for it, a plain or another team's cursor is refused, only its own dropped rows expire its cursor, and
// reprove reruns its audit only for its own changes. The owner's cursor still counts every change.
bool FMcpPathGateChangeCursorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateChangeCursor;
	using namespace McpChangeJournal;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	FJournalState& State = JournalState();
	if (!Bridge || State.Session.IsEmpty())
	{
		AddError(TEXT("No editor subsystem or change journal: the cursors cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	const TArray<FString>& Own = Fixture.A.AllowedPathPrefixes;
	const FString Theirs = Fixture.TeamB + TEXT("/C_CursorTheirs");
	const FString Mine = Fixture.TeamA + TEXT("/C_CursorMine");
	// This test may run inside a request of its own: the edits below are each their own call.
	const int32 Depth = State.RequestDepth;
	const FString RequestId = State.RequestId;
	const FString Action = State.Action;
	State.RequestDepth = 0;
	State.RequestId.Reset();

	const FString First = Cursor(Since(*Bridge, &Fixture.A, FString(), TEXT("path-gate-change-cursor-first")));
	const FString ReadFirst = Resource(Own);
	const uint64 OwnerFirst = LatestSeq();
	TestTrue(TEXT("Team A's cursor is sealed"), First.StartsWith(State.Session + TEXT(".h")));
	for (int32 Each = 0; Each < 3; ++Each)
	{
		Change(Fixture.B, Theirs);
	}
	const FMcpCapturedResponse After = Since(*Bridge, &Fixture.A, First, TEXT("path-gate-change-cursor-after"));
	TestEqual(TEXT("Team B's changes list nothing for Team A"), Listed(After), FString());
	TestEqual(TEXT("and leave its cursor as it was"), Cursor(After), First);
	TestEqual(TEXT("ue://changes reads the same for it"), Resource(Own), ReadFirst);
	TestTrue(TEXT("the owner's change number counts them"), LatestSeq() >= OwnerFirst + 3);
	TestTrue(TEXT("and the owner is told of them"), Listed(Since(*Bridge, nullptr, State.Session + TEXT(".") + LexToString(OwnerFirst),
		TEXT("path-gate-change-cursor-owner"))).Contains(Theirs));

	// A plain number, another team's cursor, or a sealed number this run never gave Team A, is no cursor of Team A's.
	const auto Refused = [&](const FString& Probe, const TCHAR* Id)
	{
		return Since(*Bridge, &Fixture.A, Probe, Id).ErrorCode == TEXT("INVALID_ARGUMENT");
	};
	TestTrue(TEXT("a plain change number is refused"), Refused(State.Session + TEXT(".") + LexToString(OwnerFirst), TEXT("path-gate-change-cursor-plain")));
	TestTrue(TEXT("so is Team B's cursor"), Refused(LatestCursorFor(Fixture.B.AllowedPathPrefixes), TEXT("path-gate-change-cursor-theirs")));
	TestTrue(TEXT("and a made-up sealed one"), Refused(State.Session + TEXT(".h0000000000000000"), TEXT("path-gate-change-cursor-made")));
	// One of an earlier editor run has expired, in either form: a held caller's plain one is from before it was held.
	const FString Expired = TEXT("CHANGE_CURSOR_EXPIRED");
	TestEqual(TEXT("a plain cursor of an earlier run has expired"),
		Since(*Bridge, &Fixture.A, TEXT("earlier0.12"), TEXT("path-gate-change-cursor-earlier")).ErrorCode, Expired);
	TestEqual(TEXT("so has a sealed one, for the owner too"),
		Since(*Bridge, nullptr, TEXT("earlier0.h0123456789abcdef"), TEXT("path-gate-change-cursor-earlier-owner")).ErrorCode, Expired);

	// Team A's own change: listed, its cursor moves, and ue://changes moves with it (one revision on).
	Change(Fixture.A, Mine);
	const FMcpCapturedResponse Own1 = Since(*Bridge, &Fixture.A, First, TEXT("path-gate-change-cursor-own"));
	TestEqual(TEXT("Team A's own change is listed"), Listed(Own1), Mine + TEXT(";"));
	TestNotEqual(TEXT("and moves its cursor"), Cursor(Own1), First);
	TestTrue(TEXT("ue://changes gives it the same cursor"), Resource(Own).StartsWith(Cursor(Own1) + TEXT(" revision ")));
	TestNotEqual(TEXT("one revision on"), Resource(Own), ReadFirst);

	// A caller's first read may come off the game thread (ue://changes), after changes to its own content: it stands where
	// it was given until the next of them, and lists none from before it.
	FMcpCapabilityPrincipal Late = Fixture.A;
	Late.AllowedPathPrefixes = {Mine};
	const FString ReadAway = Async(EAsyncExecution::Thread, [&Late]() { return Resource(Late.AllowedPathPrefixes); }).Get();
	TestEqual(TEXT("a first cursor read off the game thread stands"), Resource(Late.AllowedPathPrefixes), ReadAway);
	const FString LateCursor = LatestCursorFor(Late.AllowedPathPrefixes);
	TestEqual(TEXT("and lists nothing from before it"), Listed(Since(*Bridge, &Late, LateCursor, TEXT("path-gate-change-cursor-late"))), FString());
	Change(Fixture.A, Mine);
	TestEqual(TEXT("the next change is listed after it"), Listed(Since(*Bridge, &Late, LateCursor, TEXT("path-gate-change-cursor-late-own"))), Mine + TEXT(";"));
	TestNotEqual(TEXT("and moves it"), LatestCursorFor(Late.AllowedPathPrefixes), LateCursor);

	// A full journal dropping Team B's rows leaves Team A's cursor good; dropping one of Team A's rows after it expires it.
	FJournalEntry Dropped;
	Dropped.Path = Theirs;
	Dropped.LastSeq = Change(Fixture.B, Theirs);
	NoteDropped(MakeArrayView(&Dropped, 1));
	TestEqual(TEXT("Team B's dropped rows leave Team A's cursor good"), Since(*Bridge, &Fixture.A, Cursor(Own1), TEXT("path-gate-change-cursor-kept")).ErrorCode, FString());
	Dropped.Path = Mine;
	Dropped.LastSeq = Change(Fixture.A, Mine);
	NoteDropped(MakeArrayView(&Dropped, 1));
	TestEqual(TEXT("its own dropped row expires it"), Since(*Bridge, &Fixture.A, Cursor(Own1), TEXT("path-gate-change-cursor-gone")).ErrorCode,
		FString(TEXT("CHANGE_CURSOR_EXPIRED")));

	// reprove: a held caller's audit of no folder reads its own content, so Team B's change does not run it again.
	const McpReprove::FFootprint* Niagara = McpReprove::FindFootprint(TEXT("audit_niagara"));
	if (TestNotNull(TEXT("the Niagara audit's footprint"), Niagara))
	{
		McpReprove::FChangeSet Held;
		Held.Prefixes = Own;
		Held.Changes.Add({false, Theirs, FString(), false});
		McpReprove::FChangeSet Whole;
		Whole.Changes.Add({false, Theirs, FString()});
		McpReprove::FReach Reach;
		const TSharedPtr<FJsonObject> None = MakeShared<FJsonObject>();
		McpReprove::FollowOwn(Held);
		TestTrue(TEXT("Team B's change leaves Team A's audit"), McpReprove::Touched(*Niagara, None, Held, Reach).IsEmpty());
		TestFalse(TEXT("an owner's audit of /Game runs again"), McpReprove::Touched(*Niagara, None, Whole, Reach).IsEmpty());
		Held.Changes = {{false, Mine, FString(), true}};
		McpReprove::FollowOwn(Held);
		TestFalse(TEXT("Team A's own change runs it again"), McpReprove::Touched(*Niagara, None, Held, Reach).IsEmpty());
		// Team B's change to what Team A's content uses runs it again too: said with the user's name alone, since a row
		// naming Team B's content is left out of Team A's reply whole.
		Held.Changes = {{false, Theirs, FString(), false}};
		Held.OwnUsers = {{FName(*Mine), 0}};
		const FString Why = McpReprove::Touched(*Niagara, None, Held, Reach);
		TestTrue(TEXT("so does Team B's change to what its content uses"), Why.Contains(Mine));
		TestFalse(TEXT("which is not named"), Why.Contains(Fixture.TeamB));
	}

	State.Entries.RemoveAll([&](const FJournalEntry& Entry) { return Entry.Path == Theirs || Entry.Path == Mine; });
	Reindex(State);
	State.RequestDepth = Depth;
	State.RequestId = RequestId;
	State.Action = Action;
	return true;
}
#endif
