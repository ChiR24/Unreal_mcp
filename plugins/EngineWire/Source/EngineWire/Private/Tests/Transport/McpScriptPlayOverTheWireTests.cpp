// McpScriptPlayOverTheWireTests.cpp — a test of the game in one run_script call, as a client sends it: real requests to
// this editor's own port. The script starts Play and ends it; one that stops halfway leaves no Play behind it either.

#include "Tests/Transport/McpLoopbackRequest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/Play/McpPlaySession.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptPlayOverTheWireTest, "EngineWire.Transport.ScriptPlay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpScriptPlayOverTheWireTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const McpLoopbackRequest::FServer Server = McpLoopbackRequest::ThisEditor();
	if (Server.Port == 0)
	{
		AddInfo(TEXT("Native MCP is not serving in this editor, or has no capability token yet: nothing to ask."));
		return true;
	}
	if (McpHandlerUtils::IsPlaySessionRunning())
	{
		AddInfo(TEXT("Play runs in this editor: not a session to test on."));
		return true;
	}
	const auto Run = [&Server](const TCHAR* Script)
	{
		return McpLoopbackRequest::CallTo(Server, FString::Printf(
			TEXT(R"({"operation":"execute","capability":"system_control.run_script","params":{"deadlineMs":50000,"script":"%s"}})"), Script));
	};
	const TSharedRef<TFuture<TArray<FString>>> Job = McpLoopbackRequest::SendAll(Server, {
		Run(TEXT(R"((control_editor.play :control \"play\") (let game (control_actor.list)) (control_editor.play :control \"stop\") (return game.isPieWorld))")),
		Run(TEXT(R"((control_editor.play :control \"play\") (expect \"MCP_NoActorHasThisName exists\"))"))});
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Job]()
	{
		if (!Job->IsReady()) return false;
		const TArray<FString> Replies = Job->Get();
		TestTrue(*FString::Printf(TEXT("a script plays the game from start to stop (%s)"), *Replies[0].Right(300)),
			Replies[0].Contains(TEXT("The script ran 3 step(s)")) && Replies[0].Contains(TEXT("\"returned\":true")));
		TestTrue(TEXT("while it waits for a step, its client hears which"), Replies[0].Contains(TEXT("script step 1 (line 1): control_editor.play")));
		TestTrue(*FString::Printf(TEXT("one that stops halfway says why, its Play ended (%s)"), *Replies[1].Right(500)),
			Replies[1].Contains(TEXT("EXPECTATION_FAILED")) && Replies[1].Contains(TEXT("The Play it had started was ended.")));
		TestFalse(TEXT("and no Play is left running"), McpHandlerUtils::IsPlaySessionRunning());
		TestFalse(TEXT("nor taken for a request's that started none"), McpPlaySession::StartedByRequest(TEXT("no-such-request")));
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
