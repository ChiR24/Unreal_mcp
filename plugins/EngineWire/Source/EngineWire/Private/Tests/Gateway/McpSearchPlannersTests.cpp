// McpSearchPlannersTests.cpp — planners on the live catalog (Search/McpSearchPlanners.h): a request phrased as the step
// a caller would take by hand ("set actor transform", "spawn actor") gets a row for that step naming the engines that
// plan and apply it as a whole job, and describe lists them both ways (the step's planners, the engine's composes).

#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayDescribe.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/Search/McpSearchPlanners.h"
#include "MCP/Gateway/Search/Dense/McpDenseSearch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
TArray<TSharedPtr<FJsonValue>> PlannerTestArray(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	const TArray<TSharedPtr<FJsonValue>>* Found = nullptr;
	return Object.IsValid() && Object->TryGetArrayField(Field, Found) && Found ? *Found : TArray<TSharedPtr<FJsonValue>>();
}

TArray<FString> PlannerTestIds(const TArray<TSharedPtr<FJsonValue>>& Rows)
{
	TArray<FString> Ids;
	for (const TSharedPtr<FJsonValue>& Row : Rows) Ids.Add(Row->AsObject()->GetStringField(TEXT("capability")));
	return Ids;
}

// The planners search lists on the row of Capability for Query; empty when that row is not on the first page.
TArray<FString> PlannersOnRow(const TCHAR* Query, const TCHAR* Capability, bool& bOutListed, FString& OutMessage,
	TArray<FString>* OutAbove = nullptr)
{
	FMcpDiscoveryQuery Input;
	Input.Query = Query;
	const TSharedPtr<FJsonObject> Out = McpGatewaySearchCapabilities(Input, FMcpCapabilityStore::Get(), [](const FString&) { return true; });
	OutMessage = Out.IsValid() ? Out->GetStringField(TEXT("message")) : FString();
	bOutListed = false;
	for (const TSharedPtr<FJsonValue>& Row : PlannerTestArray(Out, TEXT("results")))
	{
		if (Row->AsObject()->GetStringField(TEXT("capability")) != Capability)
		{
			if (OutAbove) OutAbove->Add(Row->AsObject()->GetStringField(TEXT("capability")));
			continue;
		}
		bOutListed = true;
		TArray<FString> Ids = PlannerTestIds(PlannerTestArray(Row->AsObject(), TEXT("planners")));
		return Ids;
	}
	return {};
}

TSharedPtr<FJsonObject> PlannerTestDescribe(const TCHAR* Tool, const TCHAR* Action)
{
	FMcpDiscoveryQuery Input;
	Input.Tool = Tool;
	Input.Action = Action;
	Input.bHasAction = true;
	return McpGatewayDescribeCapability(Input, FMcpCapabilityStore::Get(), [](const FString&) { return true; });
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpSearchPlannersTest,
	"EngineWire.Gateway.Planners",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSearchPlannersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	if (!TestTrue(TEXT("capability store is ready"), Store.IsReady())) return false;

	// Every link is read back the other way, and none names a read.
	int32 Links = 0;
	for (const FMcpCapabilityRecord& Record : Store.GetRecords())
	{
		for (const FString& Id : Record.Composes)
		{
			++Links;
			const FMcpCapabilityRecord* Step = Store.GetRecords().FindByPredicate([&Id](const FMcpCapabilityRecord& R) { return R.Id == Id; });
			if (!TestNotNull(*FString::Printf(TEXT("%s composes %s, a capability"), *Record.Id, *Id), Step)) continue;
			TestTrue(*FString::Printf(TEXT("%s lists %s as a planner"), *Id, *Record.Id), Step->PlannedBy.Contains(Record.Id));
			TestNotEqual(*FString::Printf(TEXT("%s is no read"), *Id), Step->Effect, FString(TEXT("read")));
		}
	}
	TestTrue(TEXT("the catalog declares composes links"), Links >= 20);

	// The benchmark's own query: the step's row names the layout engines.
	bool bListed = false;
	FString Message;
	const TArray<FString> Moves = PlannersOnRow(TEXT("set actor transform"), TEXT("control_actor.set_transform"), bListed, Message);
	TestTrue(TEXT("'set actor transform' lists set_transform"), bListed);
	// Every planner of the step comes with what it does: a bare id did not lead a caller to the furnishing engine.
	TestTrue(TEXT("its row says what each layout engine does"), Moves.Contains(TEXT("control_actor.arrange_by_relations")) && Moves.Contains(TEXT("build_environment.compile_interior")));
	AddInfo(TEXT("set actor transform: ") + FString::Join(Moves, TEXT(", ")));
	TestTrue(TEXT("the reply says what planners are"), Message.Contains(TEXT("planners")));

	// Spawning furniture reaches the furnishing engine: ranked above the spawn row, so the row leaves it out, or the
	// row's first planner.
	McpDenseSearch::Warm(Store);
	TestTrue(TEXT("dense search is ready"), McpDenseSearch::WaitUntilReady(900.0));
	TArray<FString> Above;
	const TArray<FString> Spawns = PlannersOnRow(TEXT("spawn a sofa and a bed in the bedroom"), TEXT("control_actor.spawn"), bListed, Message, &Above);
	AddInfo(TEXT("spawn a sofa and a bed in the bedroom: above ") + FString::Join(Above, TEXT(", ")) + TEXT("; planners ") + FString::Join(Spawns, TEXT(", ")));
	const FString Interior = TEXT("build_environment.compile_interior");
	TestTrue(TEXT("furniture spawns reach compile_interior"), Above.Contains(Interior) || (Spawns.Num() > 0 && Spawns[0] == Interior));
	TestFalse(TEXT("a planner already on the page is not repeated"), Above.Contains(Interior) && Spawns.Contains(Interior));

	// A read lists none.
	const TArray<FString> Reads = PlannersOnRow(TEXT("get actor transform"), TEXT("control_actor.get_transform"), bListed, Message);
	TestTrue(TEXT("'get actor transform' lists get_transform"), bListed);
	TestEqual(TEXT("a read has no planners"), Reads.Num(), 0);

	// describe lists every planner of a step, and an engine's steps.
	const TArray<FString> All = PlannerTestIds(PlannerTestArray(PlannerTestDescribe(TEXT("control_actor"), TEXT("set_transform")), TEXT("planners")));
	TestTrue(TEXT("describe set_transform lists arrange_by_relations"), All.Contains(TEXT("control_actor.arrange_by_relations")));
	TestTrue(TEXT("describe set_transform lists compile_interior"), All.Contains(TEXT("build_environment.compile_interior")));
	TArray<FString> Composes;
	for (const TSharedPtr<FJsonValue>& Id : PlannerTestArray(PlannerTestDescribe(TEXT("build_environment"), TEXT("compile_interior")), TEXT("composes"))) Composes.Add(Id->AsString());
	TestTrue(TEXT("describe compile_interior lists spawn and set_transform"),
		Composes.Contains(TEXT("control_actor.spawn")) && Composes.Contains(TEXT("control_actor.set_transform")));

	// What a planner does is one clause, never a whole summary.
	for (const FMcpCapabilityRecord& Record : Store.GetRecords())
	{
		if (Record.Composes.Num() == 0) continue;
		const FString Does = McpSearchPlanners::Does(Record);
		TestTrue(*FString::Printf(TEXT("%s does: '%s'"), *Record.Id, *Does), Does.Len() > 10 && Does.Len() <= 163);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
