// McpNativeGatewayIntentFamilyTests.cpp — the 12 intent families on the live catalog: every record carries one, search
// filters by one and groups its first page by them, and describe lists them first and lists one family's capabilities
// (Search/McpSearchIntentFamilies.h).

#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayDescribe.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/Search/McpSearchIntentFamilies.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
TSharedPtr<FJsonObject> IntentTestSearch(const TCHAR* Query, const TCHAR* Intent)
{
	FMcpDiscoveryQuery Input;
	Input.Query = Query;
	if (Intent)
	{
		Input.bHasIntent = true;
		Input.Intent = Intent;
	}
	return McpGatewaySearchCapabilities(Input, FMcpCapabilityStore::Get(), [](const FString&) { return true; });
}

TArray<TSharedPtr<FJsonValue>> IntentTestArray(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	const TArray<TSharedPtr<FJsonValue>>* Found = nullptr;
	return Object.IsValid() && Object->TryGetArrayField(Field, Found) && Found ? *Found : TArray<TSharedPtr<FJsonValue>>();
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpNativeIntentFamilyTest,
	"EngineWire.Gateway.IntentFamilies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNativeIntentFamilyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	if (!TestTrue(TEXT("capability store is ready"), Store.IsReady())) return false;
	TestEqual(TEXT("twelve families"), McpIntentFamilies().Num(), 12);

	TMap<FString, int32> PerFamily;
	for (const FMcpCapabilityRecord& Record : Store.GetRecords())
	{
		TestNotNull(*FString::Printf(TEXT("%s names a family"), *Record.Id), McpFindIntentFamily(Record.Intent));
		++PerFamily.FindOrAdd(Record.Intent);
	}
	for (const FMcpIntentFamily& Family : McpIntentFamilies())
	{
		TestTrue(*FString::Printf(TEXT("%s holds a capability"), Family.Id), PerFamily.FindRef(Family.Id) > 0);
	}

	// A filtered search answers only that family, and a whole-catalog search groups its page by family.
	const TSharedPtr<FJsonObject> Verifiers = IntentTestSearch(TEXT("level"), TEXT("verify.prove"));
	const TArray<TSharedPtr<FJsonValue>> VerifierRows = IntentTestArray(Verifiers, TEXT("results"));
	TestTrue(TEXT("verify.prove answers 'level'"), VerifierRows.Num() > 0);
	for (const TSharedPtr<FJsonValue>& Row : VerifierRows)
	{
		const FMcpCapabilityRecord* Record = FMcpCanonicalRecordIndex::Get().FindById(Row->AsObject()->GetStringField(TEXT("capability")));
		TestTrue(TEXT("every row is verify.prove"), Record && Record->Intent == TEXT("verify.prove"));
	}
	TestFalse(TEXT("a filtered page carries no grouping"), Verifiers->HasField(TEXT("intents")));

	const TSharedPtr<FJsonObject> Open = IntentTestSearch(TEXT("check the level for problems"), nullptr);
	const TArray<TSharedPtr<FJsonValue>> Groups = IntentTestArray(Open, TEXT("intents"));
	TestTrue(TEXT("an open search groups its page"), Groups.Num() > 0);
	TestEqual(TEXT("groups come in the order of their best row: the first is the first row's"),
		Groups.Num() > 0 ? Groups[0]->AsObject()->GetStringField(TEXT("best")) : FString(),
		IntentTestArray(Open, TEXT("results"))[0]->AsObject()->GetStringField(TEXT("capability")));
	for (const TSharedPtr<FJsonValue>& Group : Groups)
	{
		const TSharedPtr<FJsonObject> Row = Group->AsObject();
		TestTrue(TEXT("a group is the family, how many it holds and its best, and no more"), Row->Values.Num() == 3 && Row->GetIntegerField(TEXT("count")) > 0);
		TestTrue(TEXT("and its intent is one the search filter takes"),
			IntentTestArray(IntentTestSearch(TEXT("check the level for problems"), *Row->GetStringField(TEXT("intent"))), TEXT("results")).Num() > 0);
	}
	const TSharedPtr<FJsonObject> Unknown = IntentTestSearch(TEXT("level"), TEXT("world.build"));
	TestEqual(TEXT("an unknown family is refused with the closest one"), Unknown->GetStringField(TEXT("errorCode")), FString(TEXT("UNKNOWN_INTENT")));

	// describe {} lists the 12 first; describe {intent} lists that family's capabilities.
	FMcpDiscoveryQuery Browse;
	const TSharedPtr<FJsonObject> Catalog = McpGatewayDescribeCapability(Browse, Store, [](const FString&) { return true; });
	TestEqual(TEXT("describe lists the 12 families"), IntentTestArray(Catalog, TEXT("intents")).Num(), 12);
	Browse.bHasIntent = true;
	Browse.Intent = TEXT("job.poll");
	const TSharedPtr<FJsonObject> Jobs = McpGatewayDescribeCapability(Browse, Store, [](const FString&) { return true; });
	const TArray<TSharedPtr<FJsonValue>> JobRows = IntentTestArray(Jobs, TEXT("capabilities"));
	TestEqual(TEXT("describe lists every job.poll capability"), JobRows.Num(), PerFamily.FindRef(TEXT("job.poll")));
	TestTrue(TEXT("get_task_result is a job.poll capability"), JobRows.ContainsByPredicate([](const TSharedPtr<FJsonValue>& Row)
	{
		return Row->AsObject()->GetStringField(TEXT("capability")) == TEXT("manage_tools.get_task_result");
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
