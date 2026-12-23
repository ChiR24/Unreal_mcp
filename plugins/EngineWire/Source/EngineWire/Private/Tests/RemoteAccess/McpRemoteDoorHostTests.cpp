#include "MCP/RemoteAccess/McpRemoteConfig.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/RemoteAccess/McpRemoteDoorTesting.h"

// A web page whose name was made to point at this machine (DNS rebinding) can read what the door answers it. The door
// refuses it for naming another host, and the refusal must not tell the page the address the editor answers as: the
// built-in tunnel's name is random and listed nowhere, and the owner reads it in the editor.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteDoorHostTest, "EngineWire.RemoteAccess.Door.OtherHost",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteDoorHostTest::RunTest(const FString& Parameters)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bEnabled || !McpRemoteDoorTest::Answers(Config.Port, Config.Authority))
	{
		AddWarning(TEXT("Not checked: remote access is not on here, or its door does not answer (another program may hold its port)."));
		return true;
	}
	const FString PageHost = FString::Printf(TEXT("rebound-page.invalid:%d"), Config.Port);
	const FString Reply = McpRemoteDoorTest::Ask(Config.Port, PageHost, TEXT("/"));
	TestTrue(FString::Printf(TEXT("a request naming %s is refused 421 (%s)"), *PageHost, *Reply.Left(40)),
		Reply.StartsWith(TEXT("HTTP/1.1 421")));
	FString Name = Config.Authority;
	Name.Split(TEXT(":"), &Name, nullptr);   // the host name alone, without the port
	TestFalse(TEXT("the refusal does not name the address the editor answers as"),
		Reply.Contains(Config.Authority) || (!Name.IsEmpty() && Reply.Contains(Name)));
	return true;
}
#endif
