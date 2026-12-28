// McpSearchUnclearTests.cpp — a search whose first row does not clearly answer the request says so (Search/Unclear/
// McpSearchUnclear.h): first in the reply a model reads, with no ready execute call, and only on the page it is about.
// How often it is right is EngineWire.Gateway.SearchHeldOut's to hold.

#include "MCP/Gateway/Search/Unclear/McpSearchUnclear.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Protocol/McpJsonRpcReplyCompaction.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpSearchUnclearTest,
	"EngineWire.Gateway.SearchUnclear",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSearchUnclearTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	const auto Page = [&Store](const TFunctionRef<void(FMcpDiscoveryQuery&)>& Ask, bool& bOutChanged)
	{
		FMcpDiscoveryQuery Input;
		Ask(Input);
		const TSharedPtr<FJsonObject> Found = McpGatewaySearchCapabilities(Input, Store, [](const FString&) { return true; });
		const TSharedPtr<FJsonObject> Judged = McpSearchUnclear::Judge(Found, Input, Store, false);
		bOutChanged = Judged != Found;
		return McpJsonRpcReply::MakeCompactReply(Judged);
	};

	bool bChanged = false;
	const TSharedPtr<FJsonObject> None = Page([](FMcpDiscoveryQuery& Input) { Input.Query = TEXT("send an email"); }, bChanged);
	const auto Opening = None->Values.CreateConstIterator();
	const FString First = Opening ? McpJsonKey(Opening.Key()) : FString();
	TestEqual(TEXT("a job nothing is made for: the reply opens with the note"), First, FString(TEXT("noClearMatch")));
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (TestTrue(TEXT("the nearest rows stay"), None->TryGetArrayField(TEXT("results"), Rows) && Rows->Num() > 0))
	{
		TestFalse(TEXT("and the first is no ready call"), (*Rows)[0]->AsObject()->HasField(TEXT("executeCall")) || (*Rows)[0]->AsObject()->HasField(TEXT("signature")));
		TestTrue(TEXT("but can still be described"), (*Rows)[0]->AsObject()->HasField(TEXT("nextCall")));
	}

	for (const TCHAR* Answered : {TEXT("spawn actor"), TEXT("save level"), TEXT("add variable blueprint"), TEXT("create material instance parameters")})
	{
		Page([Answered](FMcpDiscoveryQuery& Input) { Input.Query = Answered; }, bChanged);
		TestFalse(*FString::Printf(TEXT("'%s' is answered as before"), Answered), bChanged);
	}
	Page([](FMcpDiscoveryQuery& Input) { Input.Query = TEXT("I want my players to get an email whenever I release a patch"); }, bChanged);
	TestFalse(TEXT("a whole sentence is not judged: most of its words say nothing about the job"), bChanged);
	Page([](FMcpDiscoveryQuery& Input) { Input.Query = TEXT("send an email"); Input.Offset = 12; }, bChanged);
	TestFalse(TEXT("a later page is not judged again"), bChanged);
	Page([](FMcpDiscoveryQuery& Input) { Input.Query = TEXT("send an email"); Input.bHasDomain = true; Input.Domain = TEXT("audio"); }, bChanged);
	TestFalse(TEXT("nor a page the caller narrowed"), bChanged);
	Page([](FMcpDiscoveryQuery& Input) { Input.bHasDomain = true; Input.Domain = TEXT("audio"); }, bChanged);
	TestFalse(TEXT("nor a listing with no request"), bChanged);

	// "read graph as code" asked with few bytes was kept as a gap: no row fitted, though the first one answers it.
	const FString Log = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("CapabilityGaps.jsonl"));
	FString Before;
	FString After;
	FFileHelper::LoadFileToString(Before, *Log);
	FMcpDiscoveryQuery Small;
	Small.Query = TEXT("read graph as code");
	Small.MaxBytes = 100;
	const TSharedPtr<FJsonObject> NoneFits = McpGatewaySearchCapabilities(Small, Store, [](const FString&) { return true; });
	TestTrue(TEXT("no row fits so few bytes"), NoneFits->HasField(TEXT("budgetExceeded")));
	McpSearchUnclear::Judge(NoneFits, Small, Store, true);
	FFileHelper::LoadFileToString(After, *Log);
	TestEqual(TEXT("which is no gap"), After, Before);
	// Asked with 1,300 the page was empty as well: the first row kept its whole summary, 1,800 characters of it.
	Small.MaxBytes = 1300;
	Rows = nullptr;
	const TSharedPtr<FJsonObject> OneFits = McpGatewaySearchCapabilities(Small, Store, [](const FString&) { return true; });
	TestTrue(TEXT("a small page has the first row, by its first sentence"), OneFits->TryGetArrayField(TEXT("results"), Rows) && Rows->Num() > 0 &&
		(*Rows)[0]->AsObject()->GetStringField(TEXT("capability")) == TEXT("blueprint.read_graph_as_code") && !(*Rows)[0]->AsObject()->HasField(TEXT("signature")));
	// The engines a row names for the whole job are up to 1,600 more: a page that small ended before it.
	Small.Query = TEXT("spawn actor");
	Small.MaxBytes = 1000;
	Rows = nullptr;
	const TSharedPtr<FJsonObject> Unplanned = McpGatewaySearchCapabilities(Small, Store, [](const FString&) { return true; });
	TestTrue(TEXT("nor does it end before a row that names engines"), Unplanned->TryGetArrayField(TEXT("results"), Rows) && Rows->Num() > 0 &&
		(*Rows)[0]->AsObject()->GetStringField(TEXT("capability")) == TEXT("control_actor.spawn") && !(*Rows)[0]->AsObject()->HasField(TEXT("planners")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
