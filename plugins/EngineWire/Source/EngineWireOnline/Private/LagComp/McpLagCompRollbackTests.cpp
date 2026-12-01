// Copyright (c) 2025 EngineWire Contributors

#include "LagComp/McpLagComp.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLagCompRollbackTest, "EngineWire.Online.LagCompensation.Rollback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool RbHas(const TSharedPtr<FJsonObject>& Result, const TCHAR* Field, const TCHAR* Check)
{
	for (const TSharedPtr<FJsonValue>& Row : Result->GetArrayField(Field))
	{
		if (Row->AsObject()->GetStringField(TEXT("check")) == Check)
		{
			return true;
		}
	}
	return false;
}

// Two bodies moving at 300 cm/s along X for 30 steps of 1/30 s, the second 100 cm ahead; the resimulation from step 20
// replays steps 20 to 29 exactly, except that the first body takes Dv from step 20 (no drag) and, from the step it is
// more than 0.5 cm off its path, pushes the second along by Push.
McpLagComp::FRbRecord RbRecord(const FVector& Dv, bool bApplyDv, double Push)
{
	McpLagComp::FRbRecord Record;
	Record.Names = {TEXT("Pusher"), TEXT("Stacked")};
	const double Dt = 1.0 / 30.0;
	for (int32 Frame = 0; Frame < 30; ++Frame)
	{
		Record.Original.Add(Frame, {FVector(300.0 * Frame * Dt, 0.0, 0.0), FVector(100.0 + 300.0 * Frame * Dt, 0.0, 0.0)});
	}
	for (int32 Frame = 20; Frame < 30; ++Frame)
	{
		const FVector Shift = bApplyDv ? Dv * (Frame - 20) * Dt : FVector::ZeroVector;
		const TArray<FVector>& Was = Record.Original.FindChecked(Frame);
		Record.Resim.Add(Frame, {Was[0] + Shift, Was[1] + (Shift.Size() > 0.5 ? FVector(Push, 0.0, 0.0) : FVector::ZeroVector)});
		Record.StepDt.Add(Frame, Dt);
	}
	Record.LateIndex = 0;
	Record.LateDv = Dv;
	Record.bLateApplied = bApplyDv;
	return Record;
}

McpLagComp::FRollback RbRun(const McpLagComp::FRbRecord& Record)
{
	McpLagComp::FRollback Run;
	Run.AskedFrom = Run.RewoundTo = 20;
	Run.HistoryChecked = 10;
	Run.bLate = true;
	Run.LateActor = TEXT("Pusher");
	McpLagComp::FinishRollback(Record, Run);
	return Run;
}
} // namespace

bool FMcpLagCompRollbackTest::RunTest(const FString& Parameters)
{
	// The late body lands where the change puts it, and the body it pushes is not taken for a diverging resimulation.
	McpLagComp::FRollback Run = RbRun(RbRecord(FVector(60.0, 0.0, 0.0), true, 4.0));
	TestEqual(TEXT("both bodies"), Run.Bodies, 2);
	TestEqual(TEXT("30 steps recorded"), Run.Recorded, 30);
	TestEqual(TEXT("10 compared"), Run.ResimCompared, 10);
	TestTrue(TEXT("the bodies travelled"), Run.TravelCm > 200.0);
	TestTrue(TEXT("the late body is where its change puts it"), Run.ResimErrorCm < 0.001);
	TestTrue(TEXT("its shift was predicted (60 cm/s over 9 steps)"), FMath::IsNearlyEqual(Run.LateExpectedCm, 18.0, 0.01));
	TestTrue(TEXT("and shows"), FMath::IsNearlyEqual(Run.LateEffectCm, 18.0, 0.01));
	TestEqual(TEXT("the others compared only before the late body moved off its path"), Run.OthersComparedBefore, 21);
	TSharedPtr<FJsonObject> Result = McpLagComp::VerifyRollback(Run);
	TestEqual(TEXT("a sound rollback with a late input into a stack"), Result->GetStringField(TEXT("verdict")), FString(TEXT("ok")));

	// A resimulation that drops the input.
	Run = RbRun(RbRecord(FVector(60.0, 0.0, 0.0), false, 0.0));
	TestTrue(TEXT("an input never applied is ignored"), RbHas(McpLagComp::VerifyRollback(Run), TEXT("problems"), TEXT("late_input_ignored")));

	// A change too small to measure is noted, not judged ignored.
	Run = RbRun(RbRecord(FVector(1.0, 0.0, 0.0), true, 0.0));
	Result = McpLagComp::VerifyRollback(Run);
	TestFalse(TEXT("a 0.3 cm change is not judged ignored"), RbHas(Result, TEXT("problems"), TEXT("late_input_ignored")));
	TestTrue(TEXT("but noted as too small"), RbHas(Result, TEXT("notes"), TEXT("late_input_too_small")));

	// A measurable change that shows at well under half its size is ignored.
	McpLagComp::FRollback Weak = RbRun(RbRecord(FVector(60.0, 0.0, 0.0), true, 4.0));
	Weak.LateEffectCm = 3.0;
	TestTrue(TEXT("18 cm predicted, 3 cm seen"), RbHas(McpLagComp::VerifyRollback(Weak), TEXT("problems"), TEXT("late_input_ignored")));

	// Without a late input every body is compared on every step: a body off by 4 cm diverges.
	McpLagComp::FRbRecord Plain = RbRecord(FVector::ZeroVector, false, 0.0);
	Plain.LateIndex = INDEX_NONE;
	Plain.Resim.FindChecked(25)[1].X += 4.0;
	McpLagComp::FRollback Diverged;
	Diverged.AskedFrom = Diverged.RewoundTo = 20;
	McpLagComp::FinishRollback(Plain, Diverged);
	TestEqual(TEXT("all steps compared"), Diverged.OthersComparedBefore, -1);
	TestTrue(TEXT("4 cm off"), FMath::IsNearlyEqual(Diverged.ResimErrorCm, 4.0, 0.001));
	TestEqual(TEXT("at step 25"), Diverged.WorstFrame, 25);
	TestEqual(TEXT("on the stacked body"), Diverged.WorstActor, FString(TEXT("Stacked")));
	return true;
}
#endif
