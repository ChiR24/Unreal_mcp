// McpDescribeFamilyTests.cpp — a describe of a long family answers as an index of its members
// (Gateway/Describe/McpNativeGatewayDescribeFamily.h), over every family of the catalog this build ships.

#include "MCP/Gateway/Describe/McpNativeGatewayDescribeFamily.h"
#include "MCP/Gateway/Describe/McpNativeGatewayDescribeMember.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "MCP/Gateway/McpNativeGatewayDescribe.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/Search/McpSearchSupport.h"
#include "MCP/Protocol/McpJsonRpcReplyCompaction.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
TSharedPtr<FJsonObject> FamilyTestDescribe(const FMcpCapabilityRecord& Record, int32 MaxBytes)
{
	FMcpDiscoveryQuery Input;
	Input.Tool = Record.Parent;
	Input.Action = McpCapabilityPublicAction(Record);
	Input.bHasAction = true;
	Input.MaxBytes = MaxBytes;
	return McpGatewayDescribeCapability(Input, FMcpCapabilityStore::Get(), [](const FString&) { return true; });
}

int32 FamilyTestLength(const TSharedPtr<FJsonObject>& Reply)
{
	int32 Chars = 0;
	McpSearchSupport::RenderedLength(McpJsonRpcReply::MakeCompactReply(Reply), Chars);
	return Chars;
}

TArray<TSharedPtr<FJsonValue>> FamilyTestRows(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	return Object.IsValid() && Object->TryGetArrayField(Field, Rows) && Rows ? *Rows : TArray<TSharedPtr<FJsonValue>>();
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpDescribeFamilyTest,
	"EngineWire.Gateway.DescribeFamily",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDescribeFamilyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	if (!TestTrue(TEXT("the catalog is loaded"), Store.IsReady())) return false;
	FMcpDiscoveryQuery One;
	One.Tool = TEXT("manage_asset");
	One.Action = TEXT("query_asset");
	One.Param = TEXT("query");
	One.bHasAction = One.bHasParam = true;
	FString Meant;
	McpGatewayDescribeCapability(One, Store, [](const FString&) { return true; })->TryGetStringField(TEXT("param"), Meant);
	TestEqual(TEXT("a parameter asked for by the name execute takes for it is described"), Meant, FString(TEXT("searchText")));
	One.Param = TEXT("searchText, limit, noSuchThing");
	const TSharedPtr<FJsonObject> Several = McpGatewayDescribeCapability(One, Store, [](const FString&) { return true; });
	const TArray<TSharedPtr<FJsonValue>>* Told = nullptr;
	if (TestTrue(TEXT("several are described in one reply"), Several->TryGetArrayField(TEXT("parameters"), Told) && Told->Num() == 3))
	{
		TestTrue(TEXT("each with its schema"), (*Told)[0]->AsObject()->HasField(TEXT("schema")) && (*Told)[1]->AsObject()->GetStringField(TEXT("param")) == TEXT("limit"));
		TestTrue(TEXT("one that is not there says so in its place"), (*Told)[2]->AsObject()->HasField(TEXT("error")));
		TestTrue(TEXT("what they share is told once"), Several->HasField(TEXT("capability")) && !(*Told)[0]->AsObject()->HasField(TEXT("capability")));
	}
	One.Param = TEXT(",");
	const TSharedPtr<FJsonObject> None = McpGatewayDescribeCapability(One, Store, [](const FString&) { return true; });
	TestTrue(TEXT("a comma alone is told the names there are"), None.IsValid() && None->HasField(TEXT("availableParameters")));
	const auto NearestTo = [&One, &Store, &Told](const TCHAR* Tool, const TCHAR* Action, const TCHAR* Param)
	{
		One.Tool = Tool;
		One.Action = Action;
		One.Param = Param;
		const TSharedPtr<FJsonObject>* Near = nullptr;
		const TSharedPtr<FJsonObject> Said = McpGatewayDescribeCapability(One, Store, [](const FString&) { return true; });
		const TSharedPtr<FJsonObject> Of = Said->TryGetArrayField(TEXT("parameters"), Told) ? Told->Last()->AsObject() : Said; // among several, its own row
		return Of->TryGetObjectField(TEXT("nearest"), Near) && (*Near)->HasField(TEXT("schema")) ? (*Near)->GetStringField(TEXT("param")) : FString();
	};
	TestEqual(TEXT("a name that is none comes with the contract of the one it shares a word with"), NearestTo(TEXT("manage_blueprint"), TEXT("add_variable"), TEXT("type")), FString(TEXT("variableType")));
	TestEqual(TEXT("with more letters to change than another"), NearestTo(TEXT("manage_blueprint"), TEXT("compile"), TEXT("save")), FString(TEXT("saveAfterCompile")));
	TestEqual(TEXT("among several too"), NearestTo(TEXT("manage_blueprint"), TEXT("compile"), TEXT("blueprintPath, save")), FString(TEXT("saveAfterCompile")));
	TestEqual(TEXT("one that shares none with nothing"), NearestTo(TEXT("control_editor"), TEXT("screenshot"), TEXT("hideActors")), FString());
	int32 Indexed = 0;
	int32 KeptWhole = 0; // over the limit, and whole all the same: an index of it is no shorter
	int32 Before = 0;
	int32 After = 0;
	for (const FMcpCapabilityRecord& Record : Store.GetRecords())
	{
		if (Record.DispatchByActions.Num() < 2) continue;
		const TSharedPtr<FJsonObject> Whole = FamilyTestDescribe(Record, 0);
		const TSharedPtr<FJsonObject> Reply = FamilyTestDescribe(Record, McpFamilyContractChars);
		for (const TSharedPtr<FJsonValue>& Each : FamilyTestRows(Whole, TEXT("parameters")))
		{
			const TSharedPtr<FJsonObject>* Words = nullptr;
			if (!Each->AsObject()->TryGetObjectField(TEXT("describedBy"), Words)) continue;
			TSet<FString> Said;
			for (const auto& Word : (*Words)->Values)
			{
				bool bRepeated = false;
				Said.Add(Word.Value->AsString(), &bRepeated);
				TestFalse(FString::Printf(TEXT("%s: members that say the same of %s share one entry"), *Record.Id, *Each->AsObject()->GetStringField(TEXT("name"))), bRepeated);
			}
		}
		const int32 WholeChars = FamilyTestLength(Whole);
		if (WholeChars <= McpFamilyContractChars)
		{
			TestEqual(FString::Printf(TEXT("%s fits, so it is whole"), *Record.Id), FamilyTestLength(Reply), WholeChars);
			continue;
		}
		if (FamilyTestLength(Reply) == WholeChars)
		{
			++KeptWhole;
			continue;
		}
		++Indexed;
		Before += WholeChars;
		After += FamilyTestLength(Reply);
		TestTrue(FString::Printf(TEXT("%s: the index is shorter than the contract"), *Record.Id), FamilyTestLength(Reply) < WholeChars);
		// A family named after a member answers that member whole and lists the others; any other lists all.
		const TSharedPtr<FJsonObject>* Block = nullptr;
		const bool bPrimary = Reply->TryGetObjectField(TEXT("member"), Block) && Block;
		const TArray<TSharedPtr<FJsonValue>> Rows = bPrimary ? FamilyTestRows(*Block, TEXT("otherMembers")) : FamilyTestRows(Reply, TEXT("members"));
		TestEqual(FString::Printf(TEXT("%s names every member"), *Record.Id), Rows.Num() + (bPrimary ? 1 : 0), Record.DispatchByActions.Num());
		TestTrue(FString::Printf(TEXT("%s: a contract that can be run, or none at all"), *Record.Id), Reply->HasField(TEXT("inputSchema")) == bPrimary);
		// Following it must end the search for the rest: a call that answered this index again would go round for ever.
		const TSharedPtr<FJsonObject> Everything = (bPrimary ? *Block : Reply)->GetObjectField(TEXT("wholeFamily"));
		TestEqual(FString::Printf(TEXT("%s: wholeFamily answers the whole contract"), *Record.Id),
			FamilyTestLength(FamilyTestDescribe(Record, static_cast<int32>(Everything->GetNumberField(TEXT("maxBytes"))))), WholeChars);
		for (const TSharedPtr<FJsonValue>& Row : Rows)
		{
			const FString Action = Row->AsObject()->GetObjectField(TEXT("nextCall"))->GetStringField(TEXT("action"));
			TestTrue(FString::Printf(TEXT("%s: a describe of %s is that member"), *Record.Id, *Action),
				Store.FindByParentAction(Record.Parent, Action) == &Record && !McpDescribedMember(Record, Action).IsEmpty());
		}
		TestEqual(FString::Printf(TEXT("%s: a call of its own only for a runnable member"), *Record.Id), Reply->HasField(TEXT("nextCall")), bPrimary && McpRunsOnThisEngine(Record));
	}
	TestTrue(TEXT("the catalog has long families"), Indexed > 20 && KeptWhole < 4);
	AddInfo(FString::Printf(TEXT("%d long families: %d characters whole, %d as an index; %d more no shorter as one"), Indexed, Before, After, KeptWhole));

	const FMcpCapabilityRecord* const Graph = Store.FindByParentAction(TEXT("manage_blueprint"), TEXT("edit_graph"));
	if (!TestNotNull(TEXT("the graph family is there"), Graph)) return false;
	const TSharedPtr<FJsonObject> Index = FamilyTestDescribe(*Graph, McpFamilyContractChars);
	TestTrue(TEXT("edit_graph takes under 8000 characters"), FamilyTestLength(Index) < 8000);
	const TArray<TSharedPtr<FJsonValue>> Members = FamilyTestRows(Index, TEXT("members"));
	const TSharedPtr<FJsonValue>* const Create = Members.FindByPredicate([](const TSharedPtr<FJsonValue>& Row) { return Row->AsObject()->GetStringField(TEXT("value")) == TEXT("create_node"); });
	if (!TestNotNull(TEXT("it lists create_node"), Create)) return false;
	FString About;
	FString Params;
	TestTrue(TEXT("with what it does and what it takes"), (*Create)->AsObject()->TryGetStringField(TEXT("about"), About) && !About.IsEmpty() &&
		(*Create)->AsObject()->TryGetStringField(TEXT("params"), Params) && Params.Contains(TEXT("nodeType")));
	TestTrue(TEXT("a larger maxBytes answers the whole contract"), FamilyTestDescribe(*Graph, 262144)->HasField(TEXT("inputSchema")));
	return true;
}

#endif
