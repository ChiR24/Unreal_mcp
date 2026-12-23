// McpRemoteRegistryTests.cpp — the registry of self-registered apps: a full registry gives up only a registration no
// live sign-in or sign-in in progress needs, registrations are limited per minute, and a registration is answered only
// once it is saved (a failed save changes nothing); the token endpoint checks a client only for a code or token the
// editor issued. Each case works on a registry of its own (FMcpRemoteTestClientRegistry) in a temporary folder, so the
// editor's registered apps and Saved/MCP/remote-clients.json are never changed.

#include "MCP/RemoteAccess/OAuth/McpRemoteRegistry.h"

#include "MCP/RemoteAccess/OAuth/McpRemoteEndpoints.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Tests/RemoteAccess/McpRemoteSignInTesting.h"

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
FString RegisterApp(const TCHAR* Name, FMcpRemoteReply& OutReply, const TCHAR* Method = TEXT("none"))
{
	FParsedHttpRequest Request;
	Request.Method = TEXT("POST");
	Request.Path = TEXT("/oauth/register");
	Request.ContentType = TEXT("application/json");
	Request.Body = FString::Printf(TEXT("{\"client_name\":\"%s\",\"redirect_uris\":[\"%s\"],")
		TEXT("\"token_endpoint_auth_method\":\"%s\"}"), Name, McpRemoteSignInTest::Redirect, Method);
	OutReply = McpRemoteClients::Register(Request);
	const TSharedPtr<FJsonObject> Body = McpRemoteHttp::ParseJsonObject(OutReply.Body);
	return OutReply.Status == 201 && Body.IsValid() ? McpRemoteHttp::Str(*Body, TEXT("client_id")) : FString();
}

// A form posted to the token or revocation endpoint.
FMcpRemoteReply PostForm(const TCHAR* Path, const FString& Body)
{
	FParsedHttpRequest Request;
	Request.Method = TEXT("POST");
	Request.Path = Path;
	Request.ContentType = TEXT("application/x-www-form-urlencoded");
	Request.Body = Body;
	return FString(Path).EndsWith(TEXT("/revoke")) ? McpRemoteEndpoints::Revoke(Request) : McpRemoteEndpoints::Token(Request);
}

// A registry file holding 64 apps, ewd_room00 the oldest.
void WriteFullRegistry(const FString& File)
{
	FString Clients;
	for (int32 Index = 0; Index < 64; ++Index)
	{
		Clients += FString::Printf(TEXT("%s{\"client_id\":\"ewd_room%02d\",\"client_name\":\"Room\",\"redirect_uris\":")
			TEXT("[\"https://registry.example.test/cb\"],\"token_endpoint_auth_method\":\"none\",\"client_id_issued_at\":%d}"),
			Index > 0 ? TEXT(",") : TEXT(""), Index, 1000 + Index);
	}
	FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"version\":1,\"clients\":[%s]}"), *Clients), *File);
}

bool SelfRegistrationOn(FAutomationTestBase& Test)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bOAuth || !Config.bDynamicRegistration)
	{
		Test.AddInfo(TEXT("Self-registered apps are off in this editor: the registration endpoint answers 404 before the registry."));
	}
	return Config.bOAuth && Config.bDynamicRegistration;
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
	if (!McpRemoteRegistryTest::SelfRegistrationOn(*this))
	{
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteRegistrationRoomTest,
	"EngineWire.RemoteAccess.Clients.RegistrationRoom",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteRegistrationRoomTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteRegistryTest;
	if (!SelfRegistrationOn(*this))
	{
		return true;
	}
	const FString Folder = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("EngineWireRegistryTest"), TEXT(""));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Folder, false, true); };
	const FString File = FPaths::Combine(Folder, TEXT("remote-clients.json"));
	WriteFullRegistry(File);
	const McpRemoteStore::FTestScope Isolated;
	const FMcpRemoteTestClientRegistry Registry(File);
	FMcpRemotePending Pending;
	Pending.ClientId = TEXT("ewd_room00");
	TestFalse(TEXT("the oldest registered app is signing in"), McpRemoteStore::AddPending(Pending).IsEmpty());
	FMcpRemoteReply Reply;
	TArray<FString> Added;
	for (int32 Index = 0; Index < 20; ++Index)
	{
		Added.Add(RegisterApp(TEXT("Room test"), Reply));
	}
	TestFalse(TEXT("20 apps register within a minute"), Added.ContainsByPredicate([](const FString& Id) { return Id.IsEmpty(); }));
	FMcpRemoteClient Client;
	TestTrue(TEXT("each in the place of the oldest registration"), !McpRemoteClients::FindRegistered(TEXT("ewd_room01"), Client)
		&& !McpRemoteClients::FindRegistered(TEXT("ewd_room20"), Client)
		&& McpRemoteClients::FindRegistered(TEXT("ewd_room21"), Client));
	TestTrue(TEXT("never that of an app signing in"), McpRemoteClients::FindRegistered(TEXT("ewd_room00"), Client));
	// An app whose registration went between its request and its sign-in starts none, also through a link, which stays.
	Pending.bSelfRegistered = true;
	TestFalse(TEXT("the app signing in may start another"), McpRemoteStore::AddPending(Pending).IsEmpty());
	Pending.ClientId = TEXT("ewd_room01");
	bool bBusy = true, bLinkGone = true;
	TestTrue(TEXT("one whose registration is gone starts none"), McpRemoteStore::AddPending(Pending, &bBusy).IsEmpty() && !bBusy);
	const FMcpRemoteChoice Choice = McpRemoteSignInTest::ReadWriteIn(TEXT("/Game"));
	const FString Link = McpRemoteStore::CreateLink(Choice, 600);
	TestTrue(TEXT("nor through a connect link, which stays good"), McpRemoteStore::ApproveThroughLink(Pending, Link, Choice,
		bLinkGone).IsEmpty() && !bLinkGone && McpRemoteStore::PeekLink(Link));
	TestTrue(TEXT("a 21st in the same minute is refused"), RegisterApp(TEXT("Room test"), Reply).IsEmpty() && Reply.Status == 429);
	TestTrue(TEXT("for this minute"), Reply.Body.Contains(TEXT("this minute")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteTokenOrderTest,
	"EngineWire.RemoteAccess.Clients.TokenOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteTokenOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteRegistryTest;
	if (!SelfRegistrationOn(*this))
	{
		return true;
	}
	const McpRemoteStore::FTestScope Isolated;
	const FMcpRemoteTestClientRegistry Registry;
	FMcpRemoteReply Reply;
	const FString Id = RegisterApp(TEXT("Token order test"), Reply, TEXT("client_secret_post"));
	if (!TestFalse(TEXT("an app registers with a secret"), Id.IsEmpty()))
	{
		return false;
	}
	const FString Wrong = FString::Printf(TEXT("client_id=%s&client_secret=ews_wrong"), *McpRemoteHttp::UrlEncode(Id));
	// Checking the client can cost a document fetch and an assertion marker: a request with nothing the editor issued
	// is refused before it.
	Reply = PostForm(TEXT("/oauth/token"), TEXT("grant_type=authorization_code&code=ewc_never_issued&") + Wrong);
	TestTrue(TEXT("a code the editor never issued is refused before the client is checked"), Reply.Status == 400
		&& Reply.Body.Contains(TEXT("invalid_grant")));
	Reply = PostForm(TEXT("/oauth/token"), TEXT("grant_type=refresh_token&refresh_token=ewr_g_none.x.y&") + Wrong);
	TestTrue(TEXT("so is a refresh token"), Reply.Status == 400 && Reply.Body.Contains(TEXT("invalid_grant")));
	Reply = PostForm(TEXT("/oauth/token"), TEXT("grant_type=x&") + Wrong);
	TestTrue(TEXT("and a grant type the editor has none of"), Reply.Status == 400
		&& Reply.Body.Contains(TEXT("unsupported_grant_type")));
	Reply = PostForm(TEXT("/oauth/revoke"), TEXT("token=ewa_never_issued&") + Wrong);
	TestEqual(TEXT("a token the editor never issued is answered as revoked (RFC 7009 2.2)"), Reply.Status, 200);
	const FString Code = McpRemoteSignInTest::ApprovedCode(Id, TEXT("https://editor.example.test/mcp"),
		McpRemoteSignInTest::ReadWriteIn(TEXT("/Game/TokenOrder")));
	Reply = PostForm(TEXT("/oauth/token"), TEXT("grant_type=authorization_code&code=") + McpRemoteHttp::UrlEncode(Code) + TEXT("&")
		+ Wrong);
	TestTrue(TEXT("with a code it issued, the client is checked"), !Code.IsEmpty() && Reply.Status == 401
		&& Reply.Body.Contains(TEXT("invalid_client")));
	return true;
}
#endif
