// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/Python/McpPythonCoverage.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPythonCoverageTest, "EngineWire.SystemControl.PythonCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPythonCoverageTest::RunTest(const FString&)
{
	using namespace McpPythonCoverage;
	TestEqual(TEXT("a dimension is no word"), CallQuery(TEXT("set_actor_scale3d")), FString(TEXT("set actor scale")));
	TestEqual(TEXT("K2 is no word"), CallQuery(TEXT("k2_set_actor_location")), FString(TEXT("set actor location")));

	// Reflected functions by their Python names only: list.append and print are no editor calls.
	const FString Script = TEXT("import unreal\n"
		"sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)\n"
		"a = sub.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(0, 0, 0))\n"
		"a.set_actor_label('Wall_1')\n"
		"a.attach_to_actor(p, '', r, r, r, False)\n"
		"names = []\nnames.append('x')\nprint(names)\n"
		"a.set_actor_label('Wall_2')\n");
	const TArray<FString> Calls = EditorCalls(Script);
	TestTrue(TEXT("spawn_actor_from_class is an editor call"), Calls.Contains(TEXT("spawn_actor_from_class")));
	TestTrue(TEXT("set_actor_label is an editor call"), Calls.Contains(TEXT("set_actor_label")));
	TestTrue(TEXT("attach_to_actor is an editor call"), Calls.Contains(TEXT("attach_to_actor")));
	TestFalse(TEXT("append is not"), Calls.Contains(TEXT("append")));
	TestFalse(TEXT("print is not"), Calls.Contains(TEXT("print")));
	TestEqual(TEXT("each call once"), Calls.FilterByPredicate([](const FString& C) { return C == TEXT("set_actor_label"); }).Num(), 1);

	TArray<TSharedPtr<FJsonValue>> Covered;
	TArray<FString> Uncovered;
	Cover({TEXT("spawn_actor_from_class"), TEXT("attach_to_actor")}, Covered, Uncovered);
	TMap<FString, FString> ByCall;
	for (const TSharedPtr<FJsonValue>& Row : Covered)
	{
		ByCall.Add(Row->AsObject()->GetStringField(TEXT("call")), Row->AsObject()->GetStringField(TEXT("capability")));
		TestFalse(TEXT("a covered call says what its capability does"), Row->AsObject()->GetStringField(TEXT("does")).IsEmpty());
	}
	TestEqual(TEXT("spawning is control_actor spawn"), ByCall.FindRef(TEXT("spawn_actor_from_class")), FString(TEXT("control_actor.spawn")));
	TestEqual(TEXT("attaching is control_actor attach"), ByCall.FindRef(TEXT("attach_to_actor")), FString(TEXT("control_actor.attach")));
	TestEqual(TEXT("nothing left uncovered"), Uncovered.Num(), 0);
	return true;
}
#endif
