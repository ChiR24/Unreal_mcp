#include "Core/Security/McpWriteBarrier.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpUndoLedger.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Misc/AutomationTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "ScopedTransaction.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateWriteBarrierTest, "EngineWire.PathGate.WriteBarrier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A request bracket as a dispatch opens one: the undo ledger, the caller, the barrier, a handler's transaction and its
// reply. A path-restricted caller's change to another team's content is undone and its reply refused; its change to
// its own content stands, and an unrestricted caller is not watched.
bool FMcpPathGateWriteBarrierTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!GEditor || !GEditor->Trans)
	{
		AddError(TEXT("No editor transaction buffer; the barrier cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	UPhysicalMaterial* Theirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_BarrierTheirs"));
	UPhysicalMaterial* Ours = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_BarrierOurs"));
	Theirs->SetFlags(RF_Transactional);
	Ours->SetFlags(RF_Transactional);
	const float Before = Theirs->Friction;

	// One request: Edit runs as its handler would, then its reply goes as the dispatch's flush sends it.
	const auto Run = [](const FString& Id, const FMcpCapabilityPrincipal* Caller, UPhysicalMaterial* Target, float Friction,
		bool& bHeld, FString& Refusal, FString& Code)
	{
		McpUndoLedger::Begin(Id);
		{
			const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
			const McpWriteBarrier::FScope Barrier(Id);
			{
				FScopedTransaction Transaction(FText::FromString(TEXT("Mcp Barrier Probe")));
				Target->Modify();
				Target->Friction = Friction;
			}
			bHeld = McpUndoLedger::Hold(Id, []() {});
		}
		McpUndoLedger::Flush();
		McpWriteBarrier::Rollback(Id, [&Refusal, &Code](const FString& Why, const TSharedPtr<FJsonObject>&, const FString& Error)
		{
			Refusal = Why;
			Code = Error;
		});
		McpUndoLedger::End();
	};

	bool bHeld = false;
	FString Refusal, Code;
	Run(TEXT("barrier-theirs"), &Fixture.A, Theirs, 0.123f, bHeld, Refusal, Code);
	TestTrue(TEXT("a restricted caller's reply waits for its handler to return"), bHeld);
	TestEqual(TEXT("another team's asset changed is refused"), Code, FString(TEXT("PATH_NOT_PERMITTED")));
	TestTrue(TEXT("saying the change was undone"), Refusal.Contains(TEXT("1 undo step(s) it left were undone")));
	TestEqual(TEXT("and it is as it was"), Theirs->Friction, Before);

	Refusal.Reset();
	Code.Reset();
	Run(TEXT("barrier-ours"), &Fixture.A, Ours, 0.321f, bHeld, Refusal, Code);
	TestTrue(TEXT("its own asset changed is not refused"), Code.IsEmpty() && Refusal.IsEmpty());
	TestEqual(TEXT("and keeps the change"), Ours->Friction, 0.321f);

	Run(TEXT("barrier-owner"), nullptr, Theirs, 0.456f, bHeld, Refusal, Code);
	TestFalse(TEXT("an unrestricted caller's reply is not held for the barrier"), bHeld);
	TestTrue(TEXT("nor refused"), Code.IsEmpty());
	TestEqual(TEXT("and its change stands"), Theirs->Friction, 0.456f);
	// The steps left behind name objects the fixture throws away: they leave the editor's history with them.
	for (const FTransaction* Top = nullptr; GEditor->Trans->GetUndoCount() == 0 && GEditor->Trans->GetQueueLength() > 0;)
	{
		Top = GEditor->Trans->GetTransaction(GEditor->Trans->GetQueueLength() - 1);
		if (!Top || !Top->GetTitle().EqualTo(FText::FromString(TEXT("Mcp Barrier Probe"))) || !GEditor->UndoTransaction(false))
		{
			break;
		}
	}
	return true;
}
#endif
