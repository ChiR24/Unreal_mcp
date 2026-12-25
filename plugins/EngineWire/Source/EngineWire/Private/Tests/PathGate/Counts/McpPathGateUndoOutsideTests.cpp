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
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateUndoOutsideTest, "EngineWire.PathGate.UndoOutside",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateUndoOutside
{
// control_editor SubAction (with Op, a restore point's) as Caller sends it (null: the owner), its reply as sent.
FMcpCapturedResponse Call(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* SubAction, const TCHAR* Op = nullptr)
{
	static int32 Count = 0;
	const FString Id = FString::Printf(TEXT("path-gate-undo-outside-%d"), ++Count);
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("subAction"), SubAction);
	if (Op)
	{
		Body->SetStringField(TEXT("op"), Op);
		Body->SetStringField(TEXT("label"), TEXT("own point"));
	}
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, &Id, &Body]() { Bridge.RunHandlerInProcess(Id, TEXT("control_editor"), Body, nullptr); }, false);
}

// One undo step titled Title, made in a request of Caller's, that sets Mine's friction and, as a side effect of the
// caller's own edit can, each of Theirs'.
void Step(const FMcpCapabilityPrincipal* Caller, const FString& Title, UPhysicalMaterial* Mine, const TArray<UPhysicalMaterial*>& Theirs, const float Friction)
{
	static int32 Count = 0;
	McpUndoLedger::End(); // the run_tests request that runs this test may itself be recording
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	McpUndoLedger::Begin(FString::Printf(TEXT("path-gate-undo-outside-step-%d"), ++Count));
	{
		FScopedTransaction Transaction(FText::FromString(Title));
		Mine->Modify();
		Mine->Friction = Friction;
		for (UPhysicalMaterial* Material : Theirs)
		{
			Material->Modify();
			Material->Friction = Friction;
		}
	}
	McpUndoLedger::End();
}

// What Team A is told when its undo, its redo and its restore point's rollback each meet its own step that also changed
// Theirs: each refusal's code and message.
struct FRefusals
{
	FString Undo, Redo, Rollback;
};

FString Told(const FMcpCapturedResponse& Reply)
{
	return Reply.ErrorCode + TEXT(": ") + Reply.Message;
}

FRefusals Refusals(FAutomationTestBase& Test, UEngineWireSubsystem& Bridge, const FMcpPathGateFixture& Fixture, const FString& Title,
                   UPhysicalMaterial* Mine, const TArray<UPhysicalMaterial*>& Theirs)
{
	FRefusals Out;
	GEditor->Trans->Reset(FText::FromString(TEXT("Mcp path gate undo outside test")));
	Step(&Fixture.A, Title, Mine, Theirs, 0.5f);
	Out.Undo = Told(Call(Bridge, &Fixture.A, TEXT("undo")));
	Test.TestEqual(TEXT("Team A's step that changed Team B's material stands"), Mine->Friction, 0.5f);
	Test.TestTrue(TEXT("the owner undoes it"), Call(Bridge, nullptr, TEXT("undo")).bSuccess);
	Out.Redo = Told(Call(Bridge, &Fixture.A, TEXT("redo")));
	Test.TestTrue(TEXT("and redoes it"), Call(Bridge, nullptr, TEXT("redo")).bSuccess);

	GEditor->Trans->Reset(FText::FromString(TEXT("Mcp path gate undo outside test")));
	Test.TestTrue(TEXT("Team A opens its restore point"), Call(Bridge, &Fixture.A, TEXT("restore_point"), TEXT("begin")).bSuccess);
	Step(&Fixture.A, Title, Mine, Theirs, 0.75f);
	Out.Rollback = Told(Call(Bridge, &Fixture.A, TEXT("restore_point"), TEXT("rollback")));
	Test.TestEqual(TEXT("its rollback undoes nothing"), Mine->Friction, 0.75f);
	Test.TestTrue(TEXT("Team A ends its restore point"), Call(Bridge, &Fixture.A, TEXT("restore_point"), TEXT("end")).bSuccess);
	return Out;
}
} // namespace McpPathGateUndoOutside

// Team A's own step that also changed Team B's objects is refused to Team A's undo, redo and restore-point rollback, and
// each refusal reads the same whether one of Team B's objects lies in the step or two: the number is Team B's. Team A's
// step that changes only its own undoes.
bool FMcpPathGateUndoOutsideTest::RunTest(const FString& Parameters)
{
	if (!McpRequireIsolatedTest(*this)) return false;
	using namespace McpPathGateUndoOutside;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!Bridge || !GEditor->Trans)
	{
		AddError(TEXT("No EngineWire subsystem or undo buffer."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPhysicalMaterial* Mine = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_UndoOutsideMine") + Id);
	UPhysicalMaterial* First = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_UndoOutsideFirst") + Id);
	UPhysicalMaterial* Second = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_UndoOutsideSecond") + Id);
	for (UPhysicalMaterial* Material : {Mine, First, Second})
	{
		Material->SetFlags(RF_Transactional);
	}
	const FString Title = TEXT("Team A own step ") + Id;

	const FRefusals One = Refusals(*this, *Bridge, Fixture, Title, Mine, {First});
	const FRefusals Two = Refusals(*this, *Bridge, Fixture, Title, Mine, {First, Second});
	TestTrue(TEXT("Team A's undo of its own step that changed Team B's material is refused"), One.Undo.StartsWith(TEXT("PATH_NOT_PERMITTED")));
	TestTrue(TEXT("and so is its redo"), One.Redo.StartsWith(TEXT("PATH_NOT_PERMITTED")));
	TestTrue(TEXT("and its restore point's rollback"), One.Rollback.StartsWith(TEXT("PATH_NOT_PERMITTED")));
	TestEqual(TEXT("the undo refusal does not count Team B's objects"), Two.Undo, One.Undo);
	TestEqual(TEXT("nor does the redo refusal"), Two.Redo, One.Redo);
	TestEqual(TEXT("nor the rollback refusal"), Two.Rollback, One.Rollback);
	TestFalse(TEXT("nor name one"), (One.Undo + One.Redo + One.Rollback).Contains(TEXT("PM_UndoOutside")));

	// Positive control: Team A's step that changes only its own undoes.
	GEditor->Trans->Reset(FText::FromString(TEXT("Mcp path gate undo outside test")));
	Step(&Fixture.A, Title, Mine, {}, 0.25f);
	TestTrue(TEXT("Team A undoes its own step"), Call(*Bridge, &Fixture.A, TEXT("undo")).bSuccess);
	TestTrue(TEXT("which goes"), Mine->Friction != 0.25f);
	GEditor->Trans->Reset(FText::FromString(TEXT("Mcp path gate undo outside test")));
	return true;
}
#endif
