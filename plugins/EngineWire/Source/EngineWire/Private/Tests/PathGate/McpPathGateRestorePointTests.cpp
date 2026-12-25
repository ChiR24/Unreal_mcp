#include "Testing/McpIsolatedTest.h"
#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "ScopedTransaction.h"
#include "Serialization/JsonSerializer.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateRestorePointsTest, "EngineWire.PathGate.RestorePoints",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateRestorePoints
{
// A reply, its Result as text included.
FString Text(const FMcpCapturedResponse& Reply)
{
	FString Json;
	if (Reply.Result.IsValid())
	{
		FJsonSerializer::Serialize(Reply.Result.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
	}
	return Reply.Message + Json;
}

// control_editor SubAction as Caller sends it; Op for restore_point; Run names a script's own point, as run_script drives it.
FMcpCapturedResponse Send(UEngineWireSubsystem* Subsystem, const FMcpCapabilityPrincipal* Caller, const FString& SubAction,
	const FString& Op = FString(), const FString& Run = FString())
{
	static int32 Count = 0;
	const FString Id = FString::Printf(TEXT("path-gate-points-%d"), ++Count);
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("subAction"), SubAction);
	Payload->SetStringField(TEXT("op"), Op);
	Payload->SetStringField(TEXT("label"), TEXT("point"));
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	FMcpResponseCaptureRegistry::Get().Begin(Id);
	if (Run.IsEmpty())
	{
		Subsystem->RunHandlerInProcess(Id, TEXT("control_editor"), Payload, nullptr);
	}
	else
	{
		McpEditorCheckpoint::Handle(Subsystem, Id, Payload, nullptr, Run);
	}
	return FMcpResponseCaptureRegistry::Get().End(Id);
}

// One undo step titled Title that sets Material's friction, made in a request of Caller's.
void Step(const FMcpCapabilityPrincipal* Caller, const FString& Title, UPhysicalMaterial* Material, const float Friction)
{
	static int32 Count = 0;
	McpUndoLedger::End(); // the run_tests request that runs this test may itself be recording
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	McpUndoLedger::Begin(FString::Printf(TEXT("path-gate-points-step-%d"), ++Count));
	{
		FScopedTransaction Transaction(FText::FromString(Title));
		Material->Modify();
		Material->Friction = Friction;
	}
	McpUndoLedger::End();
}
} // namespace McpPathGateRestorePoints

// Restore points as two teams held to their folders share the editor's one undo history. A point begun on an empty stack
// finds a reset that took its caller's step (no rollback that undoes nothing and says it succeeded). A point opened before
// its caller was held to paths is judged as the caller is now: Team B's step is neither shown nor rolled back. Scripts run
// one at a time across callers, so one script's steps never stand in the way of another's rollback. Whose a step is stays
// known while the buffer holds it, however many steps of others come and go above it.
bool FMcpPathGateRestorePointsTest::RunTest(const FString& Parameters)
{
	if (!McpRequireIsolatedTest(*this)) return false;
	using namespace McpPathGateRestorePoints;
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!Subsystem || !GEditor->Trans)
	{
		AddError(TEXT("No EngineWire subsystem or undo buffer."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPhysicalMaterial* Mine = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_PointsMine") + Id);
	UPhysicalMaterial* Theirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_PointsTheirs") + Id);
	Mine->SetFlags(RF_Transactional);
	Theirs->SetFlags(RF_Transactional);
	const FString TheirTitle = TEXT("Team B secret step ") + Id;
	const FText ResetReason = FText::FromString(TEXT("Mcp path gate restore points test"));
	// Team A's own caller (the same identity) before a settings change held it to its folder.
	FMcpCapabilityPrincipal NotYetHeld = Fixture.A;
	NotYetHeld.AllowedPathPrefixes.Reset();

	// A point begun on an empty stack, Team A's step, then the history reset (a level load, a compile).
	GEditor->Trans->Reset(ResetReason);
	TestTrue(TEXT("Team A begins a point on an empty stack"), Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("begin")).bSuccess);
	Step(&Fixture.A, TEXT("Team A step ") + Id, Mine, 0.5f);
	GEditor->Trans->Reset(FText::FromString(TEXT("Loading map")));
	const FMcpCapturedResponse Cleared = Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("rollback"));
	TestEqual(TEXT("its rollback finds the reset"), Cleared.ErrorCode, FString(TEXT("UNDO_HISTORY_CLEARED")));
	TestTrue(TEXT("Team A ends it"), Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("end")).bSuccess);
	TestTrue(TEXT("with no reset, a point begun on an empty stack"), Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("begin")).bSuccess);
	Step(&Fixture.A, TEXT("Team A step ") + Id, Mine, 0.6f);
	TestTrue(TEXT("rolls its step back"), Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("rollback")).bSuccess && Mine->Friction != 0.6f);
	Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("end"));

	// A point opened before Team A was held to its folder, Team B's step since; Team A asks once held.
	GEditor->Trans->Reset(ResetReason);
	TestTrue(TEXT("Team A, not yet held, opens a point"), Send(Subsystem, &NotYetHeld, TEXT("restore_point"), TEXT("begin")).bSuccess);
	Step(&Fixture.B, TheirTitle, Theirs, 0.25f);
	const FMcpCapturedResponse Status = Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("status"));
	bool bOthers = false;
	TestTrue(TEXT("held now, its status names nothing of Team B's step"), Status.bSuccess && !Text(Status).Contains(TheirTitle));
	TestTrue(TEXT("and says another's lies since"), Status.Result.IsValid() && Status.Result->TryGetBoolField(TEXT("stepsByOthers"), bOthers) && bOthers);
	const FMcpCapturedResponse Blocked = Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("rollback"));
	TestEqual(TEXT("its rollback is refused over Team B's step"), Blocked.ErrorCode, FString(TEXT("USER_STEP_SINCE_RESTORE_POINT")));
	TestTrue(TEXT("naming nothing of it, undoing nothing"), !Text(Blocked).Contains(TheirTitle) && Theirs->Friction == 0.25f);
	Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("end"));

	// One script at a time: Team B's script holds its point (it waits on a step that answers later).
	const FString RunB = TEXT("path-gate-script-b-") + Id;
	const FString RunA = TEXT("path-gate-script-a-") + Id;
	TestTrue(TEXT("Team B's script opens its point"), Send(Subsystem, &Fixture.B, TEXT("restore_point"), TEXT("begin"), RunB).bSuccess);
	const FMcpCapturedResponse Second = Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("begin"), RunA);
	TestEqual(TEXT("Team A's script waits for it"), Second.ErrorCode, FString(TEXT("RESTORE_POINT_OPEN")));
	TestFalse(TEXT("told nothing of whose it is"), Text(Second).Contains(RunB) || Text(Second).Contains(TEXT("teamb")));
	TestTrue(TEXT("Team A's own point still opens"), Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("begin")).bSuccess);
	Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("end"));
	TestTrue(TEXT("Team B's script ends its point"), Send(Subsystem, &Fixture.B, TEXT("restore_point"), TEXT("end"), RunB).bSuccess);
	TestTrue(TEXT("then Team A's script opens its own"), Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("begin"), RunA).bSuccess);
	Send(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("end"), RunA);

	// Team A's step, then Team B's steps, each undone and discarded by the next, more of them than any count kept.
	GEditor->Trans->Reset(ResetReason);
	Step(&Fixture.A, TEXT("Team A step ") + Id, Mine, 0.7f);
	for (int32 Each = 0; Each < 4200; ++Each)
	{
		Step(&Fixture.B, TheirTitle, Theirs, (Each % 2) ? 0.3f : 0.35f);
		GEditor->UndoTransaction();
	}
	TestTrue(TEXT("Team A still undoes its own step"), Send(Subsystem, &Fixture.A, TEXT("undo")).bSuccess && Mine->Friction != 0.7f);
	GEditor->Trans->Reset(ResetReason);
	return true;
}
#endif
