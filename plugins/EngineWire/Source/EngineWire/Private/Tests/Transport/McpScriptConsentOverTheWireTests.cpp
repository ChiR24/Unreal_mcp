// McpScriptConsentOverTheWireTests.cpp — run_script's consent as a client meets it: real requests to this editor's own
// port. The rules have tests of their own (Scripts.Consent, Foundation.PrequeueGate.ConsentNonce); this one holds that a
// script which lists nothing runs without a grant, that one which lists a step does not, and that a grant sent where none
// is needed is neither spent nor in the way, nor one sent with a script of which nothing ran.

#include "Tests/Transport/McpLoopbackRequest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Security/McpConsentLedger.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptConsentOverTheWireTest, "EngineWire.Transport.ScriptConsent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpScriptConsentOverTheWireTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const McpLoopbackRequest::FServer Server = McpLoopbackRequest::ThisEditor();
	if (Server.Port == 0)
	{
		AddInfo(TEXT("Native MCP is not serving in this editor, or has no capability token yet: nothing to ask."));
		return true;
	}
	// The grant describe would hand out, minted once and sent with five of the calls.
	const FString Grant = FString::Printf(
		TEXT(R"(,"consent":{"capability":"system_control.run_script","acknowledge":"elevated","nonce":"%s"})"),
		*FMcpConsentLedger::Get().Mint(TEXT("system_control.run_script")));
	const auto Run = [&Server, &Grant](const TCHAR* Script, bool bLists, bool bGrant)
	{
		return McpLoopbackRequest::CallTo(Server, FString::Printf(
			TEXT(R"({"operation":"execute","capability":"system_control.run_script","params":{"script":"%s"%s}%s})"), Script,
			bLists ? TEXT(R"(,"destructive":["control_actor.delete"])") : TEXT(""), bGrant ? *Grant : TEXT("")));
	};
	// No actor has that name, so the delete that is let through finds nothing. (Not one with the word consent in it: the
	// replies are searched for that word, whatever its case.)
	const TCHAR* const Reads = TEXT(R"((let found (control_actor.list :filter \"MCP_NoActorHasThisName\")) (return found.count))");
	const TCHAR* const Deletes = TEXT(R"((control_actor.delete :actorName \"MCP_NoActorHasThisName\"))");
	const TCHAR* const Torn = TEXT(R"((control_actor.delete :actorName \"MCP_NoActorHasThisName\")");
	const TSharedRef<TFuture<TArray<FString>>> Job = McpLoopbackRequest::SendAll(Server, {
		Run(Reads, false, false), Run(Reads, false, true), Run(Deletes, false, true),
		Run(Deletes, true, false), Run(Torn, true, true), Run(Deletes, true, true), Run(Deletes, true, true), Run(Reads, false, true)});
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Job]()
	{
		if (!Job->IsReady()) return false;
		const TArray<FString> Replies = Job->Get();
		const TCHAR* const Ran = TEXT("The script ran 1 step(s)");
		const TCHAR* const Consent = TEXT("CONSENT_");
		TestTrue(TEXT("a script that lists nothing runs without a grant"), Replies[0].Contains(Ran));
		TestTrue(TEXT("and with one it does not need"), Replies[1].Contains(Ran));
		TestTrue(TEXT("a step that asks and is not listed is refused, whatever grant came with it"), Replies[2].Contains(TEXT("CONSENT_NOT_LISTED")));
		TestTrue(TEXT("a script that lists a step asks for a grant"), Replies[3].Contains(TEXT("CONSENT_REQUIRED")));
		TestTrue(TEXT("one whose bracket is missing is refused before it runs"), Replies[4].Contains(TEXT("SCRIPT_PARSE_ERROR")));
		TestTrue(TEXT("the grant, unspent till now, lets it run"), Replies[5].Contains(TEXT("control_actor.delete")) && !Replies[5].Contains(Consent));
		TestTrue(TEXT("once"), Replies[6].Contains(TEXT("CONSENT_REUSED")));
		TestTrue(TEXT("a spent grant does not stop a script that needs none"), Replies[7].Contains(Ran));
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
