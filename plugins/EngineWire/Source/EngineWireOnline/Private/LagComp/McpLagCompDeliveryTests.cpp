// Copyright (c) 2025 EngineWire Contributors

#include "LagComp/McpLagComp.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLagCompDeliveryTest, "EngineWire.Online.LagCompensation.Delivery", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// 30 Hz physics, a 150 ms round trip (75 ms one way: 3 ticks), a 90 ms buffer (3 ticks), 2 inputs per packet, 1 s of history.
McpLagComp::FFacts DeliveryFacts()
{
	McpLagComp::FFacts Facts;
	Facts.StepMs = 1000.0 / 30.0;
	Facts.MaxLatencyMs = 1000.0;
	Facts.TargetLatencyMs = 150.0;
	Facts.bDeliveryKnown = true;
	Facts.Delivery.Inputs = Facts.Delivery.InputsStart = Facts.Delivery.InputsMax = 2;
	Facts.Delivery.BufferMs = Facts.Delivery.BufferMaxMs = 90.0;
	return Facts;
}

TSharedPtr<FJsonObject> Deliver(const McpLagComp::FFacts& Facts, TArray<TSharedPtr<FJsonValue>>& Problems)
{
	Problems.Reset();
	return McpLagComp::CheckDelivery(Facts, Problems);
}
} // namespace

bool FMcpLagCompDeliveryTest::RunTest(const FString& Parameters)
{
	TArray<TSharedPtr<FJsonValue>> Problems;
	McpLagComp::FFacts Facts = DeliveryFacts();
	TSharedPtr<FJsonObject> Out = Deliver(Facts, Problems);
	TestTrue(TEXT("searched to the end"), Out->GetBoolField(TEXT("exhaustive")));
	TestEqual(TEXT("75 ms is 3 ticks"), static_cast<int32>(Out->GetNumberField(TEXT("delayTicksMax"))), 3);
	TestFalse(TEXT("a steady network leaves no hole"), Out->GetBoolField(TEXT("inputHole")));
	TestEqual(TEXT("no problem"), Problems.Num(), 0);

	// One lost packet: its input rides the next one, a tick later but within the 6-tick lead.
	Facts.LossBurst = 1;
	TestFalse(TEXT("one loss is covered by the redundant input"), Deliver(Facts, Problems)->GetBoolField(TEXT("inputHole")));

	// Two in a row: the input sent first is in no packet that arrives. Shortest: sync, lost, lost.
	Facts.LossBurst = 2;
	Out = Deliver(Facts, Problems);
	TestTrue(TEXT("two losses with two inputs per packet"), Out->GetBoolField(TEXT("inputHole")));
	TestEqual(TEXT("the shortest schedule: sync, two losses, the hole"), Out->GetArrayField(TEXT("holeSchedule")).Num(), 4);
	TestEqual(TEXT("input_hole"), Problems.Num() > 0 ? Problems[0]->AsObject()->GetStringField(TEXT("check")) : FString(), FString(TEXT("input_hole")));
	TestTrue(TEXT("without scaling the hole persists"), Problems.ContainsByPredicate([](const TSharedPtr<FJsonValue>& Row) { return Row->AsObject()->GetStringField(TEXT("check")) == TEXT("input_hole_persists"); }));
	Facts.Delivery.Inputs = Facts.Delivery.InputsMax = 3;
	TestFalse(TEXT("three inputs per packet cover two losses"), Deliver(Facts, Problems)->GetBoolField(TEXT("inputHole")));

	// Scaling from two inputs to three: the quiet floor has the hole, the ceiling covers it, so it does not persist.
	Facts.Delivery.Inputs = 2;
	Out = Deliver(Facts, Problems);
	TestTrue(TEXT("the floor has the hole"), Out->GetBoolField(TEXT("inputHole")));
	TestFalse(TEXT("the ceiling covers two losses"), Out->GetObjectField(TEXT("ceiling"))->GetBoolField(TEXT("inputHole")));
	TestFalse(TEXT("so it does not persist"), Problems.ContainsByPredicate([](const TSharedPtr<FJsonValue>& Row) { return Row->AsObject()->GetStringField(TEXT("check")) == TEXT("input_hole_persists"); }));
	// Three in a row beat three inputs per packet, unless the buffer's ceiling gives the late packets time.
	Facts.LossBurst = 3;
	TestTrue(TEXT("three losses beat the input ceiling"), Deliver(Facts, Problems)->GetObjectField(TEXT("ceiling"))->GetBoolField(TEXT("inputHole")));
	TestTrue(TEXT("input_hole_persists"), Problems.ContainsByPredicate([](const TSharedPtr<FJsonValue>& Row) { return Row->AsObject()->GetStringField(TEXT("check")) == TEXT("input_hole_persists"); }));

	// An actor that overrides its delivery is checked on its own and named.
	Facts = DeliveryFacts();
	Facts.LossBurst = 2;
	McpLagComp::FDelivery Own = Facts.Delivery;
	Own.Actor = TEXT("BP_Kart");
	Own.Inputs = Own.InputsStart = Own.InputsMax = 4;
	Facts.ActorDeliveries.Add(Own);
	Out = Deliver(Facts, Problems);
	TestEqual(TEXT("one actor checked"), Out->GetArrayField(TEXT("actors")).Num(), 1);
	TestFalse(TEXT("four inputs per packet cover it"), Out->GetArrayField(TEXT("actors"))[0]->AsObject()->GetBoolField(TEXT("inputHole")));

	// Jitter past the buffer: synced on a fast packet, a slow one misses its tick, though nothing is lost.
	Facts = DeliveryFacts();
	Facts.JitterMs = 150.0;
	Out = Deliver(Facts, Problems);
	TestTrue(TEXT("jitter larger than the buffer"), Out->GetBoolField(TEXT("inputHole")));
	TestEqual(TEXT("from no delay"), static_cast<int32>(Out->GetNumberField(TEXT("delayTicksMin"))), 0);
	Facts.JitterMs = 30.0;
	TestFalse(TEXT("jitter inside the buffer"), Deliver(Facts, Problems)->GetBoolField(TEXT("inputHole")));

	// 200 ms of history (6 frames) against a 6-tick lead: a correction for a guessed input comes from 9 ticks back.
	Facts = DeliveryFacts();
	Facts.LossBurst = 2;
	Facts.MaxLatencyMs = 200.0;
	Out = Deliver(Facts, Problems);
	TestTrue(TEXT("a correction from past the history"), Out->GetBoolField(TEXT("rewindPastHistory")));
	TestTrue(TEXT("rewind_past_history"), Problems.ContainsByPredicate([](const TSharedPtr<FJsonValue>& Row) { return Row->AsObject()->GetStringField(TEXT("check")) == TEXT("rewind_past_history"); }));
	Facts.MaxLatencyMs = 300.0;
	TestFalse(TEXT("9 frames of history reach it"), Deliver(Facts, Problems)->GetBoolField(TEXT("rewindPastHistory")));

	// In order, a slow packet holds back the next one: a jitter spike then leaves a run of holes, not one.
	Facts = DeliveryFacts();
	Facts.JitterMs = 150.0;
	Facts.bInOrder = true;
	TestTrue(TEXT("in order, jitter still leaves a hole"), Deliver(Facts, Problems)->GetBoolField(TEXT("inputHole")));
	return true;
}
#endif
