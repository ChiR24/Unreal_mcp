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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateUndoTest, "EngineWire.PathGate.UndoHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A call as Caller makes it (null: a caller not held to paths), its reply captured whole, Result as text included.
struct FCall
{
	FMcpCapturedResponse Reply;
	FString Text;
};

FCall Call(UEngineWireSubsystem* Subsystem, const FMcpCapabilityPrincipal* Caller, const FString& SubAction, const FString& Op = FString())
{
	static int32 Count = 0;
	const FString Id = FString::Printf(TEXT("path-gate-undo-%d"), ++Count);
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("subAction"), SubAction);
	if (!Op.IsEmpty())
	{
		Payload->SetStringField(TEXT("op"), Op);
		Payload->SetStringField(TEXT("label"), TEXT("own point"));
	}
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	FMcpResponseCaptureRegistry::Get().Begin(Id);
	Subsystem->RunHandlerInProcess(Id, TEXT("control_editor"), Payload, nullptr);
	FCall Out;
	Out.Reply = FMcpResponseCaptureRegistry::Get().End(Id);
	Out.Text = Out.Reply.Message;
	if (Out.Reply.Result.IsValid())
	{
		FString Json;
		FJsonSerializer::Serialize(Out.Reply.Result.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
		Out.Text += Json;
	}
	return Out;
}

// One undo step titled Title that sets Material's friction, made in a request of Caller's.
void Step(const FMcpCapabilityPrincipal* Caller, const FString& Title, UPhysicalMaterial* Material, const float Friction)
{
	static int32 Count = 0;
	McpUndoLedger::End(); // the run_tests request that runs this test may itself be recording
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	McpUndoLedger::Begin(FString::Printf(TEXT("path-gate-undo-step-%d"), ++Count));
	{
		FScopedTransaction Transaction(FText::FromString(Title));
		Material->Modify();
		Material->Friction = Friction;
	}
	McpUndoLedger::End();
}
} // namespace

// The editor's one undo history, as two teams held to their folders share it. Cleared by another's level load, Team A is
// not told which level; with Team B's step on top, Team A's undo and redo are refused, naming nothing of it; Team A's own step undoes and redoes. Each caller has its own restore point:
// Team B's is not Team A's to read or end and does not keep Team A from opening one; Team A's lists only its own steps
// (stepsByOthers says Team B's lies since), refuses to roll back over Team B's step without naming it, and rolls back
// once only its own steps lie since. A caller not held to paths undoes any step.
bool FMcpPathGateUndoTest::RunTest(const FString& Parameters)
{
	if (!McpRequireIsolatedTest(*this)) return false;
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!Subsystem || !GEditor->Trans)
	{
		AddError(TEXT("No EngineWire subsystem or undo buffer."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPhysicalMaterial* Mine = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_UndoMine") + Id);
	UPhysicalMaterial* Theirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_UndoTheirs") + Id);
	Mine->SetFlags(RF_Transactional);
	Theirs->SetFlags(RF_Transactional);
	const FString TheirTitle = TEXT("Team B secret step ") + Id;
	const FString MyTitle = TEXT("Team A own step ") + Id;
	const auto Silent = [&TheirTitle, &Id](const FCall& Done) { return !Done.Text.Contains(TheirTitle) && !Done.Text.Contains(TEXT("PM_UndoTheirs") + Id) && !Done.Text.Contains(TEXT("their point")); };

	// The history cleared by another's level load: the engine's reason names that level, which Team A is not told.
	const FString TheirMap = TEXT("L_UndoTheirs") + Id;
	GEditor->Trans->Reset(FText::FromString(TEXT("Loading map: ") + TheirMap));
	const FCall Nothing = Call(Subsystem, &Fixture.A, TEXT("undo"));
	TestEqual(TEXT("with nothing to undo"), Nothing.Reply.ErrorCode, FString(TEXT("NOTHING_TO_UNDO")));
	TestFalse(TEXT("Team A is not told what cleared the history"), Nothing.Text.Contains(TheirMap));
	TestTrue(TEXT("a caller not held to paths is"), Call(Subsystem, nullptr, TEXT("undo")).Text.Contains(TheirMap));
	GEditor->Trans->Reset(FText::FromString(TEXT("Mcp path gate undo test")));

	// Team B opens its own restore point and makes a step.
	TSharedPtr<FJsonObject> TheirPoint = MakeShared<FJsonObject>();
	TheirPoint->SetStringField(TEXT("subAction"), TEXT("restore_point"));
	TheirPoint->SetStringField(TEXT("op"), TEXT("begin"));
	TheirPoint->SetStringField(TEXT("label"), TEXT("their point"));
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.B);
		FMcpResponseCaptureRegistry::Get().Begin(TEXT("path-gate-undo-their-point"));
		Subsystem->RunHandlerInProcess(TEXT("path-gate-undo-their-point"), TEXT("control_editor"), TheirPoint, nullptr);
		TestTrue(TEXT("Team B opens its restore point"), FMcpResponseCaptureRegistry::Get().End(TEXT("path-gate-undo-their-point")).bSuccess);
	}
	Step(&Fixture.B, TheirTitle, Theirs, 0.25f);

	const FCall Undo = Call(Subsystem, &Fixture.A, TEXT("undo"));
	TestEqual(TEXT("Team A may not undo Team B's step"), Undo.Reply.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	TestTrue(TEXT("and is told nothing of it"), Silent(Undo));
	TestEqual(TEXT("which stands"), Theirs->Friction, 0.25f);
	const FCall Status = Call(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("status"));
	TestEqual(TEXT("Team B's restore point is not Team A's to read"), Status.Reply.ErrorCode, FString(TEXT("NO_RESTORE_POINT")));
	TestTrue(TEXT("nor named to it"), Silent(Status));
	TestEqual(TEXT("nor to end"), Call(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("end")).Reply.ErrorCode, FString(TEXT("NO_RESTORE_POINT")));
	const FCall Begin = Call(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("begin"));
	TestTrue(TEXT("nor does it keep Team A from opening its own"), Begin.Reply.bSuccess && Silent(Begin));

	// Team A's step, then Team B's on top of it.
	Step(&Fixture.A, MyTitle, Mine, 0.5f);
	Step(&Fixture.B, TheirTitle, Theirs, 0.75f);
	const FCall Listed = Call(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("status"));
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	bool bOthers = false;
	TestTrue(TEXT("Team A's restore point lists its own step only"), Listed.Reply.Result.IsValid() &&
		Listed.Reply.Result->TryGetArrayField(TEXT("steps"), Rows) && Rows && Rows->Num() == 1 && Listed.Text.Contains(MyTitle));
	TestTrue(TEXT("and says another's lies since"), Listed.Reply.Result.IsValid() &&
		Listed.Reply.Result->TryGetBoolField(TEXT("stepsByOthers"), bOthers) && bOthers);
	TestTrue(TEXT("naming nothing of it"), Silent(Listed));
	const FCall Blocked = Call(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("rollback"));
	TestEqual(TEXT("its rollback is refused over Team B's step"), Blocked.Reply.ErrorCode, FString(TEXT("USER_STEP_SINCE_RESTORE_POINT")));
	TestTrue(TEXT("without naming it"), Silent(Blocked));
	TestTrue(TEXT("and undoes nothing"), Mine->Friction == 0.5f && Theirs->Friction == 0.75f);

	// Team B takes its step back: only Team A's own lies since its point.
	TestTrue(TEXT("Team B undoes its own step"), Call(Subsystem, &Fixture.B, TEXT("undo")).Reply.bSuccess);
	TestEqual(TEXT("which goes"), Theirs->Friction, 0.25f);
	TestTrue(TEXT("Team A rolls its own point back"), Call(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("rollback")).Reply.bSuccess);
	TestTrue(TEXT("undoing its own step only"), Mine->Friction != 0.5f && Theirs->Friction == 0.25f);
	TestTrue(TEXT("Team A redoes its own step"), Call(Subsystem, &Fixture.A, TEXT("redo")).Reply.bSuccess);
	TestEqual(TEXT("which comes back"), Mine->Friction, 0.5f);
	const FCall Redo = Call(Subsystem, &Fixture.A, TEXT("redo"));
	TestEqual(TEXT("Team A may not redo Team B's step"), Redo.Reply.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	TestTrue(TEXT("and is told nothing of it"), Silent(Redo));
	TestEqual(TEXT("which stays undone"), Theirs->Friction, 0.25f);
	TestTrue(TEXT("Team A undoes its own step"), Call(Subsystem, &Fixture.A, TEXT("undo")).Reply.bSuccess);
	TestTrue(TEXT("a caller not held to paths redoes it"), Call(Subsystem, nullptr, TEXT("redo")).Reply.bSuccess);
	TestTrue(TEXT("and Team B's"), Call(Subsystem, nullptr, TEXT("redo")).Reply.bSuccess && Theirs->Friction == 0.75f);

	TestTrue(TEXT("Team A ends its own point"), Call(Subsystem, &Fixture.A, TEXT("restore_point"), TEXT("end")).Reply.bSuccess);
	TestTrue(TEXT("and Team B's is still open"), Call(Subsystem, &Fixture.B, TEXT("restore_point"), TEXT("end")).Reply.bSuccess);
	GEditor->Trans->Reset(FText::FromString(TEXT("Mcp path gate undo test")));
	return true;
}
#endif
