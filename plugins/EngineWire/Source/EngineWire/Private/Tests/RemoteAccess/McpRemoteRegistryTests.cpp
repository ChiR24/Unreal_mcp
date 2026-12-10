// McpRemoteRegistryTests.cpp — the registry of self-registered apps: a full registry gives up only a registration no
// live sign-in needs, and a registration is answered only once it is saved (a failed save changes nothing). Each case
// works on a registry of its own (FMcpRemoteTestClientRegistry) in a temporary folder, so the editor's registered apps
// and Saved/MCP/remote-clients.json are never changed.

#include "MCP/RemoteAccess/OAuth/McpRemoteRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace McpRemoteRegistryTest
{
// A registration as an app posts it; the client_id the editor answered with, empty when it refused.
FString RegisterApp(const TCHAR* Name, FMcpRemoteReply& OutReply)
{
	FParsedHttpRequest Request;
	Request.Method = TEXT("POST");
	Request.Path = TEXT("/oauth/register");
	Request.ContentType = TEXT("application/json");
	Request.Body = FString::Printf(TEXT("{\"client_name\":\"%s\",\"redirect_uris\":[\"https://registry.example.test/cb\"],")
		TEXT("\"token_endpoint_auth_method\":\"none\"}"), Name);
	OutReply = McpRemoteClients::Register(Request);
	const TSharedPtr<FJsonObject> Body = McpRemoteHttp::ParseJsonObject(OutReply.Body);
	return OutReply.Status == 201 && Body.IsValid() ? McpRemoteHttp::Str(*Body, TEXT("client_id")) : FString();
}

FString FileText(const FString& Path)
{
	FString Text;
	FFileHelper::LoadFileToString(Text, *Path);
	return Text;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteReclaimRegistrationTest,
	"EngineWire.RemoteAccess.Clients.ReclaimRegistration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteReclaimRegistrationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpRegisteredClients Clients;
	const TCHAR* const Ids[] = { TEXT("ewd_oldest"), TEXT("ewd_middle"), TEXT("ewd_newest") };
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FMcpRemoteClient Client;
		Client.ClientId = Ids[Index];
		Client.RegisteredAt = 1000 + Index * 100;
		Clients.Add(Client.ClientId, Client);
	}
	TestEqual(TEXT("with no sign-in, the oldest registration goes"), McpRemoteRegistry::Reclaimable(Clients, {}),
		FString(TEXT("ewd_oldest")));
	TestEqual(TEXT("a signed-in app's registration is kept, the next oldest goes"),
		McpRemoteRegistry::Reclaimable(Clients, { TEXT("ewd_oldest") }), FString(TEXT("ewd_middle")));
	TestEqual(TEXT("a client_id differing only in case is another app"),
		McpRemoteRegistry::Reclaimable(Clients, { TEXT("EWD_OLDEST") }), FString(TEXT("ewd_oldest")));
	TestTrue(TEXT("when every app is signed in, none goes (the registration is refused)"),
		McpRemoteRegistry::Reclaimable(Clients, { TEXT("ewd_oldest"), TEXT("ewd_middle"), TEXT("ewd_newest") }).IsEmpty());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteRegistrySavedFirstTest,
	"EngineWire.RemoteAccess.Clients.RegistrySavedFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteRegistrySavedFirstTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bOAuth || !Config.bDynamicRegistration)
	{
		AddInfo(TEXT("Self-registered apps are off in this editor: the registration endpoint answers 404 before the registry."));
		return true;
	}
	const FString Folder = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("EngineWireRegistryTest"), TEXT(""));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Folder, false, true); };
	AddExpectedError(TEXT("could not write"), EAutomationExpectedErrorFlags::Contains, 1);  // the write this test blocks
	FString First;
	FMcpRemoteClient Client;
	{
		const FMcpRemoteTestClientRegistry Registry(FPaths::Combine(Folder, TEXT("remote-clients.json")));
		FMcpRemoteReply Reply;
		First = McpRemoteRegistryTest::RegisterApp(TEXT("Saved first"), Reply);
		if (!TestFalse(TEXT("an app registers"), First.IsEmpty()))
		{
			return false;
		}
		TestTrue(TEXT("into the test's own file, before it is answered"), McpRemoteRegistryTest::FileText(Registry.GetFile()).Contains(First));
		// A folder where the registry's temporary file goes: the next write cannot happen.
		IFileManager::Get().MakeDirectory(*(Registry.GetFile() + TEXT(".tmp")), true);
		const FString Second = McpRemoteRegistryTest::RegisterApp(TEXT("Not saved"), Reply);
		TestEqual(TEXT("a registration that cannot be saved is refused"), Reply.Status, 500);
		TestTrue(TEXT("as a server error"), Reply.Body.Contains(TEXT("server_error")));
		TestFalse(TEXT("and hands out no client id or secret"),
			!Second.IsEmpty() || Reply.Body.Contains(TEXT("ewd_")) || Reply.Body.Contains(TEXT("ews_")));
		TestTrue(TEXT("the registration made before it is kept"), McpRemoteClients::FindRegistered(First, Client));
		TestTrue(TEXT("in the file as well"), McpRemoteRegistryTest::FileText(Registry.GetFile()).Contains(First));
	}
	TestFalse(TEXT("the editor's own registry never had the test's app"), McpRemoteClients::FindRegistered(First, Client));
	TestFalse(TEXT("and the test's file went with its registry"),
		IFileManager::Get().FileExists(*FPaths::Combine(Folder, TEXT("remote-clients.json"))));
	return true;
}
#endif
