// McpRemoteClientTests.cpp — how the authorization server treats the apps that sign in: the name an app gives is shown
// and logged as one line. Every case builds its own values and never reaches the editor's grants, clients or files.

#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteClientNameTest,
	"EngineWire.RemoteAccess.Clients.Names",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteClientNameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("a plain name is kept"), McpRemoteClients::PrintableName(TEXT("Claude")), FString(TEXT("Claude")));
	TestEqual(TEXT("and trimmed"), McpRemoteClients::PrintableName(TEXT("  ChatGPT \t")), FString(TEXT("ChatGPT")));
	const FString Forged = McpRemoteClients::PrintableName(TEXT("App\r\nLogMcpRemoteAccess: Warning: approved\n"));
	TestFalse(TEXT("a line break never reaches the log"), Forged.Contains(TEXT("\n")) || Forged.Contains(TEXT("\r")));
	TestEqual(TEXT("each control character becomes a space"), Forged, FString(TEXT("App  LogMcpRemoteAccess: Warning: approved")));
	FString Separators = TEXT("A");
	for (const uint32 Code : { 0x7Fu, 0x85u, 0x9Bu, 0x2028u, 0x2029u })
	{
		Separators.AppendChar(static_cast<TCHAR>(Code));
	}
	Separators.AppendChar(TEXT('B'));
	TestEqual(TEXT("DEL, C1 controls and Unicode line separators too"), McpRemoteClients::PrintableName(Separators),
		FString(TEXT("A     B")));
	TestEqual(TEXT("a name is at most 100 characters"), McpRemoteClients::PrintableName(FString::ChrN(300, TEXT('x'))).Len(), 100);
	TestTrue(TEXT("a name of control characters only is empty (the caller names the app by its host)"),
		McpRemoteClients::PrintableName(TEXT("\n\r\t\x1b")).IsEmpty());
	TestEqual(TEXT("letters beyond ASCII are kept"), McpRemoteClients::PrintableName(TEXT("Café アプリ")),
		FString(TEXT("Café アプリ")));
	return true;
}
#endif
