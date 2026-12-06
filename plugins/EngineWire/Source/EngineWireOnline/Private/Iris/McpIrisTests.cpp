// Copyright (c) 2025 EngineWire Contributors

#include "Iris/McpIris.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpIrisTest, "EngineWire.Online.Iris", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool IrHas(const TSharedPtr<FJsonObject>& Result, const TCHAR* Field, const TCHAR* Check)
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

FString IrNote(const TSharedPtr<FJsonObject>& Result, const TCHAR* Check)
{
	for (const TSharedPtr<FJsonValue>& Row : Result->GetArrayField(TEXT("notes")))
	{
		if (Row->AsObject()->GetStringField(TEXT("check")) == Check)
		{
			return Row->AsObject()->GetStringField(TEXT("text"));
		}
	}
	return FString();
}
} // namespace

bool FMcpIrisTest::RunTest(const FString& Parameters)
{
	McpIris::FFacts On;
	On.bIrisBuilt = On.bIrisEnabled = On.bPushModel = On.bStructCheck = true;
	On.ReplicatedClasses = 2;
	On.ReplicatedProperties = 5;
	TestEqual(TEXT("Iris on with push model is sound"), McpIris::Verify(On)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));

	McpIris::FFacts Graph = On;
	Graph.ReplicationDriver = TEXT("/Script/MyGame.MyReplicationGraph");
	TestTrue(TEXT("a Replication Graph beside Iris"), IrHas(McpIris::Verify(Graph), TEXT("problems"), TEXT("replication_graph_unused")));
	Graph.bIrisEnabled = false;
	TestFalse(TEXT("is the legacy system's to use"), IrHas(McpIris::Verify(Graph), TEXT("problems"), TEXT("replication_graph_unused")));
	TestTrue(TEXT("Iris off is noted"), IrHas(McpIris::Verify(Graph), TEXT("notes"), TEXT("iris_disabled")));

	McpIris::FFacts Ignored = On;
	Ignored.Ignored.Add({TEXT("BP_Gun_C"), TEXT("LastHit"), TEXT("HitResult")});
	const TSharedPtr<FJsonObject> Result = McpIris::Verify(Ignored);
	TestTrue(TEXT("a struct whose NetSerialize Iris skips"), IrHas(Result, TEXT("problems"), TEXT("ignored_net_serialize")));

	McpIris::FFacts Polling = On;
	Polling.bPushModel = false;
	TestTrue(TEXT("polling without push model"), IrHas(McpIris::Verify(Polling), TEXT("notes"), TEXT("push_model_off")));

	McpIris::FFacts Stale = On;
	Stale.bGameNetDriver = true;
	Stale.bIrisRunningKnown = true;
	TestTrue(TEXT("a session started before Iris was turned on"), IrHas(McpIris::Verify(Stale), TEXT("problems"), TEXT("iris_not_running")));
	Stale.bIrisRunning = true;
	TestEqual(TEXT("and one started after"), McpIris::Verify(Stale)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));

	McpIris::FFacts NotBuilt = On;
	NotBuilt.bIrisBuilt = false;
	TestTrue(TEXT("Iris on in a target built without it"), IrHas(McpIris::Verify(NotBuilt), TEXT("problems"), TEXT("iris_not_built")));
	TestEqual(TEXT("IrisBuilt follows the target's bUseIris"), McpIris::IrisBuilt(), MCP_WITH_IRIS != 0);

	// The subobject list note says why a class is still off once the default is on.
	McpIris::FFacts ListOff = On;
	ListOff.SubObjectListOff.Add(TEXT("BP_Pickup_C"));
	const FString Before = IrNote(McpIris::Verify(ListOff), TEXT("subobject_list_off"));
	ListOff.bDefaultSubObjectList = true;
	const FString After = IrNote(McpIris::Verify(ListOff), TEXT("subobject_list_off"));
	TestTrue(TEXT("the default off: the note names the variable to turn on"), Before.Contains(TEXT("makes it the default")));
	TestTrue(TEXT("the default on: the note says the defaults predate it or the class opts out"), After.Contains(TEXT("until the editor restarts")));
	return true;
}
#endif
