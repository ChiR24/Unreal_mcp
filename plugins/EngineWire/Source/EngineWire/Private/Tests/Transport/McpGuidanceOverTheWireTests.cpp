// McpGuidanceOverTheWireTests.cpp — what a caller is told beside its answer, as it arrives: real requests to this editor's
// own port, through the whole transport. The rules have tests of their own (Gateway.SearchUnclear,
// Execute.RepeatedCallHint, the opening text's unit test); this one holds that the transport applies them.

#include "Tests/Transport/McpLoopbackRequest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGuidanceOverTheWireTest, "EngineWire.Transport.Guidance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpGuidanceOverTheWireTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const McpLoopbackRequest::FServer Server = McpLoopbackRequest::ThisEditor();
	if (Server.Port == 0)
	{
		AddInfo(TEXT("Native MCP is not serving in this editor, or has no capability token yet: nothing to ask."));
		return true;
	}
	TArray<FString> Requests = {McpLoopbackRequest::PostTo(FString::Printf(TEXT("127.0.0.1:%d"), Server.Port), Server.Head,
		TEXT(R"({"jsonrpc":"2.0","id":1,"method":"server/discover"})"))};
	const TCHAR* const Calls[] = {
		TEXT(R"({"operation":"search","query":"send an email"})"),
		TEXT(R"({"operation":"search","query":"spawn actor"})"),
		TEXT(R"({"operation":"execute","capability":"blueprint.inspect_graph","params":{"info":"functions","words":"game time"}})"),
		TEXT(R"({"operation":"execute","capability":"blueprint.inspect_graph","params":{"info":"functions","words":"random number in range"}})"),
		TEXT(R"({"operation":"execute","capability":"blueprint.inspect_graph","params":{"info":"functions","words":"distance between actors"}})")};
	for (const TCHAR* Arguments : Calls)
	{
		Requests.Add(McpLoopbackRequest::CallTo(Server, Arguments));
	}

	// The unclear search is kept in the project's gap log: that is put back as it was.
	const FString GapLog = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("CapabilityGaps.jsonl"));
	FString Before;
	const bool bHadLog = FFileHelper::LoadFileToString(Before, *GapLog);
	const TSharedRef<TFuture<TArray<FString>>> Job = McpLoopbackRequest::SendAll(Server, Requests);
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Job, GapLog, Before, bHadLog]()
	{
		if (!Job->IsReady()) return false;
		const TArray<FString> Replies = Job->Get();
		FString After;
		FFileHelper::LoadFileToString(After, *GapLog);
		if (bHadLog) FFileHelper::SaveStringToFile(Before, *GapLog, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		else IFileManager::Get().Delete(*GapLog);

		for (const FString& Reply : Replies) TestTrue(*FString::Printf(TEXT("answered (%s)"), *Reply.Left(60)), Reply.StartsWith(TEXT("HTTP/1.1 200")));
		TestTrue(TEXT("the opening text says to search before calling a job missing"), Replies[0].Contains(TEXT("search for it before you say so")));
		TestTrue(TEXT("a job nothing is made for: the reply says that nothing clearly matches"), Replies[1].Contains(TEXT("noClearMatch")));
		TestFalse(TEXT("and hands over no ready call"), Replies[1].Contains(TEXT("executeCall")));
		TestTrue(TEXT("and the search is kept"), After.Contains(TEXT("send an email")));
		TestTrue(TEXT("a search with an answer is as before"), !Replies[2].Contains(TEXT("noClearMatch")) && Replies[2].Contains(TEXT("control_actor.spawn")));
		const TCHAR* const Hint = TEXT("searches takes a list of {words}");
		TestTrue(TEXT("the first two lookups are only answered"), Replies[3].Contains(TEXT("GetGameTimeInSeconds")) && !Replies[3].Contains(Hint) && !Replies[4].Contains(Hint));
		TestTrue(TEXT("the third says that one call takes the rest"), Replies[5].Contains(Hint));
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
