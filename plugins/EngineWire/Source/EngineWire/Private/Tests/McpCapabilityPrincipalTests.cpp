#include "Foundation/McpCapabilityPrincipal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "EngineWireSettings.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "McpCapabilityScopes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpCapabilityPrincipalResolveTest,
	"EngineWire.Foundation.CapabilityPrincipal.Resolve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpCapabilityPrincipalResolveTest::RunTest(const FString& Parameters)
{
	AddExpectedError(TEXT("Ignoring scoped capability token"), EAutomationExpectedErrorFlags::Contains, 0); // the refused admin token is logged
	(void)Parameters;
	UEngineWireSettings* Settings = NewObject<UEngineWireSettings>();
	// This is a config=Game class, so a fresh instance inherits whatever the
	// DEPLOYED DefaultGame.ini holds. Clear the fields under test first: an
	// inherited entry whose profile collides with one below would otherwise be
	// dropped as a duplicate and silently change what this test proves.
	Settings->ScopedCapabilityTokens.Empty();
	Settings->CapabilityToken = TEXT("legacy-secret");

	FMcpScopedCapabilityToken Reader;
	Reader.Profile = TEXT("Reader");
	Reader.Token = TEXT("reader-secret");
	Reader.Scopes = { EMcpCapabilityScope::Read };
	Settings->ScopedCapabilityTokens.Add(Reader);

	FMcpScopedCapabilityToken BadAdmin;
	BadAdmin.Profile = TEXT("BadAdmin");
	BadAdmin.Token = TEXT("badadmin-secret");
	BadAdmin.Scopes = { EMcpCapabilityScope::Admin };
	Settings->ScopedCapabilityTokens.Add(BadAdmin);

	{
		FMcpPrincipalResolveRequest Request;
		Request.PresentedToken = TEXT("legacy-secret");
		Request.bRequireToken = true;
		const FMcpCapabilityPrincipal Principal = McpCapabilityPrincipal::Resolve(Request, *Settings);
		TestTrue(TEXT("legacy identity"), Principal.Identity == TEXT("legacy"));
		TestTrue(TEXT("legacy authenticated"), Principal.bAuthenticated);
		TestTrue(TEXT("legacy is admin (destructive allowed)"), Principal.IsScopeAuthorized(EMcpCapabilityScope::Destructive));
		TestTrue(TEXT("legacy is explicitly deprecated"), Principal.bDeprecated);
	}

	{
		FMcpPrincipalResolveRequest Request;
		Request.PresentedToken = TEXT("reader-secret");
		Request.bRequireToken = true;
		const FMcpCapabilityPrincipal Principal = McpCapabilityPrincipal::Resolve(Request, *Settings);
		TestTrue(TEXT("scoped identity normalized"), Principal.Identity == TEXT("scoped:reader"));
		TestTrue(TEXT("reader has read"), Principal.IsScopeAuthorized(EMcpCapabilityScope::Read));
		TestFalse(TEXT("read does not imply write"), Principal.IsScopeAuthorized(EMcpCapabilityScope::Write));
		TestFalse(TEXT("read does not imply destructive"), Principal.IsScopeAuthorized(EMcpCapabilityScope::Destructive));
		TestFalse(TEXT("scoped never gets admin"), Principal.IsScopeAuthorized(EMcpCapabilityScope::Admin));
		TestFalse(TEXT("scoped is not deprecated"), Principal.bDeprecated);
	}

	{
		FMcpPrincipalResolveRequest Request;
		Request.PresentedToken = TEXT("badadmin-secret");
		Request.bRequireToken = true;
		const FMcpCapabilityPrincipal Principal = McpCapabilityPrincipal::Resolve(Request, *Settings);
		TestFalse(TEXT("scoped-admin entry is ignored (token unauthenticated)"), Principal.bAuthenticated);
	}

	{
		FMcpPrincipalResolveRequest Request;
		Request.PresentedToken = TEXT("does-not-match");
		Request.bRequireToken = true;
		const FMcpCapabilityPrincipal Principal = McpCapabilityPrincipal::Resolve(Request, *Settings);
		TestFalse(TEXT("wrong token is unauthenticated"), Principal.bAuthenticated);
	}

	{
		FMcpPrincipalResolveRequest Request;
		Request.bIsLoopback = true;
		Request.bRequireToken = false;
		const FMcpCapabilityPrincipal Principal = McpCapabilityPrincipal::Resolve(Request, *Settings);
		TestTrue(TEXT("no-token loopback binds loopback identity"), Principal.Identity == TEXT("loopback"));
		TestTrue(TEXT("no-token loopback is admin"), Principal.IsScopeAuthorized(EMcpCapabilityScope::Admin));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpCapabilityPrincipalRecentRevisionTest,
	"EngineWire.Foundation.CapabilityPrincipal.RecentRevision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The revision the live log reads once per line. It reads the token again at most once a window, and a token replaced
// more than a window ago is seen, so a principal resolved under the old one is sent no line from then on; a request's
// revision sees a change at once. Assigning an explicit CapabilityToken stands in for a replaced token file: it changes
// the effective token with no edit generation, as the file does, and the real file is neither read nor written.
bool FMcpCapabilityPrincipalRecentRevisionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UEngineWireSettings* Settings = NewObject<UEngineWireSettings>();
	Settings->ScopedCapabilityTokens.Empty();
	Settings->CapabilityToken = TEXT("recent-old");
	FMcpPrincipalResolveRequest Request;
	Request.PresentedToken = TEXT("recent-old");
	Request.bRequireToken = true;

	const double Start = FPlatformTime::Seconds();
	const int32 Generation = UEngineWireSettings::GetEditGeneration();
	const FMcpCapabilityPrincipal Old = McpCapabilityPrincipal::Resolve(Request, *Settings);
	TestTrue(TEXT("the principal is resolved under the old token"), Old.bAuthenticated);
	Settings->CapabilityToken = TEXT("recent-new");
	const double ChangedAt = FPlatformTime::Seconds();
	const uint32 Within = McpCapabilityPrincipal::RecentAuthorityRevision(*Settings);
	// Judged only when all of this fell inside one window and nothing else rebuilt the table meanwhile. A settings edit
	// shows in the generation. A request on another thread rebuilds the table for the project's own settings and this
	// call rebuilds it back, a move of two or more. A move of one can then only be this call reading the token again,
	// as a request's revision would.
	if (FPlatformTime::Seconds() - Start < McpCapabilityPrincipal::RecentAuthorityWindowSeconds &&
		Generation == UEngineWireSettings::GetEditGeneration() && Within - Old.AuthorityRevision <= 1u)
	{
		TestEqual(TEXT("within the window the token is not read again"), Within, Old.AuthorityRevision);
	}
	else
	{
		AddInfo(TEXT("Not judged whether the token is read again within the window: the window passed, or the table was rebuilt meanwhile."));
	}

	FPlatformProcess::ConditionalSleep([ChangedAt]()
	{
		return FPlatformTime::Seconds() - ChangedAt > McpCapabilityPrincipal::RecentAuthorityWindowSeconds;
	}, 0.01f);
	const uint32 After = McpCapabilityPrincipal::RecentAuthorityRevision(*Settings);
	TestNotEqual(TEXT("a window after the token changed, a principal resolved under the old one is stale"),
		After, Old.AuthorityRevision);

	Settings->CapabilityToken = TEXT("recent-newest");
	TestNotEqual(TEXT("a request's revision sees a change at once"), McpCapabilityPrincipal::AuthorityRevision(*Settings), After);
	return true;
}
#endif
