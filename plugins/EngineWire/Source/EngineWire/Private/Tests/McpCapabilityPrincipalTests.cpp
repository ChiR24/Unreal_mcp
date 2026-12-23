#include "Foundation/McpCapabilityPrincipal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "EngineWireSettings.h"
#include "Foundation/Authority/McpAuthorityTable.h"
#include "Foundation/BridgeHelpers/Security/McpCapToken.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "McpCapabilityScopes.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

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
	FMcpCapabilityPrincipalTokenFileRevisionTest,
	"EngineWire.Foundation.CapabilityPrincipal.TokenFileRevision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The revision the live log reads once per line (StatAuthorityRevision asks it of the project's table), on a token file of
// the test's own: replacing the project's would revoke the connection running the test. A token file written over,
// renamed over (written in the same second as the one it replaces) or removed moves it at the very next call, so a
// principal resolved under the old token is sent no line from then on; while the file is unchanged and its times lie far
// enough before the last read, it is read again only every two seconds. An explicit settings token wins over the file and is seen at once.
bool FMcpCapabilityPrincipalTokenFileRevisionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Dir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("EngineWireTokenFile"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const FString File = FPaths::Combine(Dir, TEXT("capability-token"));
	const FString Beside = File + TEXT(".new");
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Dir, false, true); };
	UEngineWireSettings* Settings = NewObject<UEngineWireSettings>();
	Settings->ScopedCapabilityTokens.Empty();
	Settings->CapabilityToken.Empty();         // the token file holds the token
	Settings->bRequireCapabilityToken = false; // and a removed one leaves none, rather than a new one written
	FMcpAuthorityTable Table(File);
	// Past the two seconds a stat's times must lie before a read for a later write to show in them.
	const auto Settle = []()
	{
		const double From = FPlatformTime::Seconds();
		FPlatformProcess::ConditionalSleep([From]() { return FPlatformTime::Seconds() - From > 2.5; }, 0.05f);
	};

	if (!TestTrue(TEXT("the first token file is written"), McpCapabilityTokenStore::WriteTokenFile(McpCapabilityTokenStore::GenerateRandomToken(), File)))
	{
		return false;
	}
	uint32 Old = 0;
	const FMcpTokenCandidates Resolved = Table.Read(*Settings, Old);
	TestTrue(TEXT("its token is the one a caller presents"), Resolved.IsValid() && Resolved->Num() == 1 && (*Resolved)[0].Principal.Identity == TEXT("legacy-store"));
	Settle();
	TestEqual(TEXT("read again once its times settled, the same token keeps the revision"), Table.StatRevision(*Settings), Old);
	int32 Reads = Table.ReadsSoFar();
	bool bKept = true;
	for (int32 Line = 0; Line < 100; ++Line)
	{
		bKept &= Table.StatRevision(*Settings) == Old;
	}
	TestTrue(TEXT("an unchanged token file keeps the revision line after line"), bKept);
	TestEqual(TEXT("and is not read for them"), Table.ReadsSoFar(), Reads);
	Settle();
	TestEqual(TEXT("an unchanged stat stands for the file two seconds, no longer"), Table.StatRevision(*Settings), Old);
	TestEqual(TEXT("so the file is read again then"), Table.ReadsSoFar(), Reads + 1);

	McpCapabilityTokenStore::WriteTokenFile(McpCapabilityTokenStore::GenerateRandomToken(), File);
	const uint32 Written = Table.StatRevision(*Settings);
	TestNotEqual(TEXT("a token file written over is seen at the next line, with no wait"), Written, Old);
	// A new token file written beside it in the same second, then renamed over it once both have settled.
	McpCapabilityTokenStore::WriteTokenFile(McpCapabilityTokenStore::GenerateRandomToken(), Beside);
	Settle();
	TestEqual(TEXT("read again once settled, the written token keeps its revision"), Table.StatRevision(*Settings), Written);
	if (!TestTrue(TEXT("the new token file is renamed over the old"), IFileManager::Get().Move(*File, *Beside)))
	{
		return false;
	}
	const uint32 Renamed = Table.StatRevision(*Settings);
	TestNotEqual(TEXT("a token file renamed over it is seen at the next line"), Renamed, Written);
	IFileManager::Get().Delete(*File);
	const uint32 Removed = Table.StatRevision(*Settings);
	TestNotEqual(TEXT("and so is one removed"), Removed, Renamed);

	Settings->CapabilityToken = McpCapabilityTokenStore::GenerateRandomToken();
	const uint32 Explicit = Table.StatRevision(*Settings);
	TestNotEqual(TEXT("a token set in the settings, with no edit generation, is seen at once"), Explicit, Removed);
	Reads = Table.ReadsSoFar();
	TestTrue(TEXT("and while it stays, the revision stays"), Table.StatRevision(*Settings) == Explicit && Table.StatRevision(*Settings) == Explicit);
	TestEqual(TEXT("with no read"), Table.ReadsSoFar(), Reads);
	uint32 Requested = 0;
	Settings->CapabilityToken = McpCapabilityTokenStore::GenerateRandomToken();
	Table.Read(*Settings, Requested);
	TestNotEqual(TEXT("a request's read sees a change at once"), Requested, Explicit);
	return true;
}
#endif
