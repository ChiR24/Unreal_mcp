#include "Core/Security/McpWriteBarrier.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Domains/AssetWorkflow/Enums/McpAssetEnumShared.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Kismet2/EnumEditorUtils.h"
#include "Misc/AutomationTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Safety/McpSafeOperationsEnumUndo.h"
#include "ScopedTransaction.h"
#include "Tests/PathGate/McpPathGateFixture.h"

namespace McpPathGateBarrierSettle
{
const TCHAR* const Probe = TEXT("Mcp Barrier Settle Probe");

// What a request's reply became when it went.
struct FBracketReply
{
	bool bRefused = false;
	FString Message;
	TSharedPtr<FJsonObject> Result;
};

// One bracket of a request, as a dispatch or RunLatentReply opens one: the undo ledger, the caller, the barrier and
// the handler's Work; then, when bReply, its reply as the funnel sends it, and the end of the bracket as the dispatch
// ends one (SettleBracket after the held reply went).
FBracketReply Bracket(const FString& Id, const FMcpCapabilityPrincipal* Caller, bool bReply, TFunctionRef<void()> Work)
{
	FBracketReply Reply;
	McpUndoLedger::Begin(Id);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
		const McpWriteBarrier::FScope Barrier(Id);
		Work();
	}
	McpUndoLedger::Flush();
	if (bReply)
	{
		Reply.bRefused = McpWriteBarrier::Rollback(Id, [&Reply](const FString& Why, const TSharedPtr<FJsonObject>& Result, const FString&)
		{
			Reply.Message = Why;
			Reply.Result = Result;
		});
	}
	McpWriteBarrier::SettleBracket(Id);
	McpUndoLedger::End();
	return Reply;
}

// A handler's undo step: Target's friction set.
void SetFriction(UPhysicalMaterial* Target, float Friction)
{
	FScopedTransaction Transaction(FText::FromString(Probe));
	Target->Modify();
	Target->Friction = Friction;
}

// The probe steps a test left on top of the history name objects the fixture throws away: they leave it with them. No
// probe step holds an enum with values (the one enum a probe records has none, so restoring it asserts nothing on any
// engine version): each can be undone here.
void DropProbeSteps()
{
	while (GEditor->Trans->GetUndoCount() == 0 && GEditor->Trans->GetQueueLength() > 0)
	{
		const FTransaction* Top = GEditor->Trans->GetTransaction(GEditor->Trans->GetQueueLength() - 1);
		if (!Top || !Top->GetTitle().ToString().StartsWith(TEXT("Mcp Barrier")) || !GEditor->UndoTransaction(false))
		{
			return;
		}
	}
}
} // namespace McpPathGateBarrierSettle

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateBarrierSettleTest, "EngineWire.PathGate.WriteBarrierSettle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The barrier keeps what a request changed under the request's own id, whole, and for that request alone; a request that
// has not answered when its bracket ends has its outside change undone then, before another call stacks a step on it;
// the refusal counts nothing outside the caller's paths; nothing is read off the game thread; and what a request was
// not given is kept on its own record.
bool FMcpPathGateBarrierSettleTest::RunTest(const FString& Parameters)
{
	using namespace McpPathGateBarrierSettle;
	(void)Parameters;
	if (!GEditor || !GEditor->Trans)
	{
		AddError(TEXT("No editor transaction buffer; the barrier cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	UPhysicalMaterial* Theirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_SettleTheirs"));
	UPhysicalMaterial* Ours = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_SettleOurs"));
	Theirs->SetFlags(RF_Transactional);
	Ours->SetFlags(RF_Transactional);
	const float Before = Theirs->Friction;
	const FString Tag = FGuid::NewGuid().ToString(EGuidFormats::Digits);

	// A step's id is its own key: what it changed is not filed under the id it starts with.
	const FBracketReply Step = Bracket(Tag + TEXT("#step1"), &Fixture.A, true, [&]() { SetFriction(Theirs, 0.11f); });
	TestTrue(TEXT("a request under an id holding #step is refused for another team's change"), Step.bRefused);
	TestEqual(TEXT("and the change is undone"), Theirs->Friction, Before);
	const FBracketReply Shorter = Bracket(Tag, nullptr, true, [&]() { SetFriction(Ours, 0.22f); });
	TestFalse(TEXT("a later request under the shorter id is not refused for it"), Shorter.bRefused);
	TestEqual(TEXT("and its change stands"), Ours->Friction, 0.22f);

	// A request whose reply comes in a later bracket, with another call's step pushed in between.
	const FString Parked = Tag + TEXT("-parked");
	Bracket(Parked, &Fixture.A, false, [&]() { SetFriction(Theirs, 0.33f); });
	TestEqual(TEXT("an outside change is undone as the bracket that made it ends without a reply"), Theirs->Friction, Before);
	TestTrue(TEXT("and the request's reply is still to be refused"), McpWriteBarrier::Breached(Parked));
	Bracket(Tag + TEXT("-between"), nullptr, true, [&]() { SetFriction(Ours, 0.44f); });
	const FBracketReply Late = Bracket(Parked, &Fixture.A, true, []() {});
	TestTrue(TEXT("its reply in a later bracket is the refusal"), Late.bRefused);
	TestEqual(TEXT("another call's step pushed meanwhile stands"), Ours->Friction, 0.44f);
	TestEqual(TEXT("and the outside change stays undone"), Theirs->Friction, Before);
	TestFalse(TEXT("its record went with its reply"), McpWriteBarrier::Breached(Parked));

	// The refusal names and counts nothing outside the caller's paths: its own undo steps, and whether all went.
	TestTrue(TEXT("the refusal has a result"), Late.Result.IsValid());
	if (Late.Result.IsValid())
	{
		for (const TCHAR* Key : {TEXT("outsideChanges"), TEXT("openLevelOutside"), TEXT("notUndone")})
		{
			TestFalse(FString::Printf(TEXT("no %s in the refusal"), Key), Late.Result->HasField(Key));
		}
		TestEqual(TEXT("its own undo steps"), static_cast<int32>(Late.Result->GetNumberField(TEXT("undoneSteps"))), 1);
		TestTrue(TEXT("all of the change undone"), Late.Result->GetBoolField(TEXT("fullyUndone")));
	}
	TestFalse(TEXT("the message counts no package"), Late.Message.Contains(TEXT("package(s)")));
	TestFalse(TEXT("nor says whether a level open in the editor was among them"), Late.Message.Contains(TEXT("level open")));

	// Off the game thread (a queue rejection's reply) nothing is read, held or undone.
	const FString Off = Tag + TEXT("-offthread");
	bool bReadOff = true;
	const FBracketReply OffReply = Bracket(Off, &Fixture.A, false, [&]()
	{
		SetFriction(Theirs, 0.55f);
		bReadOff = Async(EAsyncExecution::Thread, [Off]()
		{
			const bool bRefused = McpWriteBarrier::Rollback(Off, [](const FString&, const TSharedPtr<FJsonObject>&, const FString&) {});
			return bRefused || McpWriteBarrier::Breached(Off) || McpUndoLedger::Hold(Off, []() {});
		}).Get();
	});
	TestFalse(TEXT("off the game thread the barrier and the undo ledger answer nothing"), bReadOff);
	TestTrue(TEXT("and the record waits for the reply on the game thread"),
		McpWriteBarrier::Rollback(Off, [](const FString&, const TSharedPtr<FJsonObject>&, const FString&) {}));
	TestEqual(TEXT("its change undone"), Theirs->Friction, Before);

	// What a step was not given is kept on its request's record while that request runs, and on no later one's.
	if (McpHandlerUtils::GetEditorWorldUnheld())
	{
		const FString Parent = Tag + TEXT("-parent");
		const FString StepId = Parent + TEXT("#step1");
		const auto ReadWorld = []() { McpHandlerUtils::GetEditorWorld(); };
		McpPrequeueGate::RememberRequestPrincipal(Parent, Fixture.A);
		McpPrequeueGate::RememberStepPrincipal(StepId, Parent, Fixture.A);
		Bracket(StepId, &Fixture.A, false, ReadWorld);
		TestTrue(TEXT("a step not given the open level marks its request, whose reply says so"), McpPrequeueGate::IsRequestWithheld(Parent));
		McpPrequeueGate::ForgetRequestPrincipal(Parent);
		McpPrequeueGate::RememberRequestPrincipal(Parent, FMcpCapabilityPrincipal());
		TestFalse(TEXT("a later request under that id starts with nothing"), McpPrequeueGate::IsRequestWithheld(Parent));
		TestFalse(TEXT("and the first one's step is no step of it"), McpPrequeueGate::IsStepRequest(StepId, Parent));
		Bracket(StepId, &Fixture.A, false, ReadWorld);
		TestFalse(TEXT("so the late work of that step marks nothing of it"), McpPrequeueGate::IsRequestWithheld(Parent));
		McpPrequeueGate::ForgetRequestPrincipal(StepId);
		McpPrequeueGate::ForgetRequestPrincipal(Parent);
		const FString Unknown = Tag + TEXT("-unknown");
		Bracket(Unknown + TEXT("#step1"), &Fixture.A, false, ReadWorld);
		TestFalse(TEXT("an id that only starts with another's marks nothing of it"), McpPrequeueGate::IsRequestWithheld(Unknown));
	}
	DropProbeSteps();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateBarrierEnumTest, "EngineWire.PathGate.WriteBarrierEnum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The barrier's undo never applies a step that holds an enum's saved state (from UE 5.7 that crashes the editor), and
// split_enum leaves no such step: its display names are one step undo can apply.
bool FMcpPathGateBarrierEnumTest::RunTest(const FString& Parameters)
{
	using namespace McpPathGateBarrierSettle;
	(void)Parameters;
	if (!GEditor || !GEditor->Trans)
	{
		AddError(TEXT("No editor transaction buffer; the barrier cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	UPhysicalMaterial* Theirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_EnumTheirs"));
	Theirs->SetFlags(RF_Transactional);
	const float Before = Theirs->Friction;
	// An enum with no values: the guard refuses its saved state, which this engine restores without asserting.
	UEnum* Held = Fixture.Make<UEnum>(Fixture.TeamA, TEXT("E_BarrierHeld"));
	Held->SetFlags(RF_Transactional);
	const FString Tag = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FBracketReply Guarded = Bracket(Tag + TEXT("-enum"), &Fixture.A, true, [&]()
	{
		FScopedTransaction Transaction(FText::FromString(Probe));
		Held->Modify();
		Theirs->Modify();
		Theirs->Friction = 0.66f;
	});
	TestTrue(TEXT("a change outside the caller's paths is refused"), Guarded.bRefused);
	const bool bAll = Guarded.Result.IsValid() && Guarded.Result->GetBoolField(TEXT("fullyUndone"));
#if MCP_UNDO_ENUM_RESTORE_CRASHES
	TestFalse(TEXT("a step holding an enum's saved state is not undone"), bAll);
	TestNotEqual(TEXT("so its change stays"), Theirs->Friction, Before);
	TestTrue(TEXT("and the refusal says it could not be undone safely"), Guarded.Message.Contains(TEXT("cannot undo safely")));
#else
	TestTrue(TEXT("before UE 5.7 such a step is undone"), bAll);
	TestEqual(TEXT("with its change"), Theirs->Friction, Before);
#endif
	DropProbeSteps();

	// split_enum, run as a path-restricted caller's request in its own folder.
	UPackage* SourcePackage = McpCreatePackageOrNull(Fixture.TeamA + TEXT("/E_SplitSource"));
	Fixture.Packages.Add(SourcePackage);
	UUserDefinedEnum* Source = Cast<UUserDefinedEnum>(FEnumEditorUtils::CreateUserDefinedEnum(
		SourcePackage, FName(TEXT("E_SplitSource")), RF_Public | RF_Standalone | RF_Transactional));
	Fixture.Keep(Source);
	TArray<TPair<FName, int64>> Names;
	Names.Emplace(*Source->GenerateFullEnumName(TEXT("Red")), static_cast<int64>(0));
	Names.Emplace(*Source->GenerateFullEnumName(TEXT("Green")), static_cast<int64>(1));
	MCP_SET_ENUMS(Source, Names, Source->GetCppForm());
	// A display name of its own, so the split must set it on the value it makes (set outside any step: an enum of the test's).
	Source->DisplayNameMap.Add(*Source->GetNameStringByIndex(0), FText::FromString(TEXT("Crimson")));
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("enumPath"), Source->GetPathName());
	Params->SetStringField(TEXT("newEnumName"), TEXT("E_SplitMade"));
	Params->SetStringField(TEXT("path"), Fixture.TeamA);
	Params->SetNumberField(TEXT("index"), 0);
	Params->SetBoolField(TEXT("save"), false);
	const FString Split = Tag + TEXT("-split");
	int32 Steps = 0;
	int32 Unsafe = 0;
	bool bSplit = false;
	McpUndoLedger::Begin(Split);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		const McpWriteBarrier::FScope Barrier(Split);
		TSharedPtr<FJsonObject> Out;
		// A split that went names the enum it made and no error (its result carries no success field).
		bSplit = HandleEnumSplit(TEXT("split_enum"), Params, Out) && Out.IsValid() && !Out->HasField(TEXT("error")) && Out->HasField(TEXT("enumPath"));
	}
	for (int32 Index = GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount() - 1; Index >= 0; --Index)
	{
		const FTransaction* Step = GEditor->Trans->GetTransaction(Index);
		if (!Step || !McpUndoLedger::IsBracketStep(Step->GetContext().TransactionId, Split))
		{
			break;
		}
		++Steps;
		Unsafe += McpStepRestoresEnum(Step) ? 1 : 0;
	}
	McpUndoLedger::End();
	UUserDefinedEnum* Made = FindObject<UUserDefinedEnum>(nullptr, *(Fixture.TeamA + TEXT("/E_SplitMade.E_SplitMade")));
	// What it left is read only from a split that went: one refused leaves no step, and proves nothing.
	TestTrue(TEXT("split_enum runs for Team A in its own folder"), bSplit);
	TestNotNull(TEXT("and makes its enum"), Made);
	TestEqual(TEXT("split_enum leaves no step that holds an enum's saved state"), Unsafe, 0);
	TestEqual(TEXT("its display names are one step"), Steps, 1);
	if (Made)
	{
		Fixture.Packages.Add(Made->GetOutermost());
		Fixture.Keep(Made);
		TestEqual(TEXT("the value it made takes the source's display name"), Made->GetDisplayNameTextByIndex(0).ToString(), FString(TEXT("Crimson")));
		// Its step names the enum the fixture throws away: undone here, as undo can apply it, giving the name back.
		int32 Undone = 0;
		for (; Undone < Steps && Unsafe == 0 && GEditor->UndoTransaction(false); ++Undone)
		{
		}
		TestEqual(TEXT("its step undoes"), Undone, Steps);
		TestEqual(TEXT("and the value has its name from before the split"), Made->GetDisplayNameTextByIndex(0).ToString(), FString(TEXT("Red")));
	}
	TestFalse(TEXT("a request in its own folder is not refused"),
		McpWriteBarrier::Rollback(Split, [](const FString&, const TSharedPtr<FJsonObject>&, const FString&) {}));
	return true;
}
#endif
