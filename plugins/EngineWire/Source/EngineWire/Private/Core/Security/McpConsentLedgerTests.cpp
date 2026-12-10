// McpConsentLedgerTests.cpp — why a nonce is not issued (McpConsentLedger.h): CONSENT_NOT_ISSUED said "missing, made up,
// or too old" for all of them, so an app whose grant the editor's restart had ended could not tell that from a mistake.

#include "Core/Security/McpConsentLedger.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpConsentLedgerWhyNotIssuedTest,
    "EngineWire.Core.Security.ConsentLedger.WhyNotIssued",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpConsentLedgerWhyNotIssuedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    FMcpConsentLedger& Ledger = FMcpConsentLedger::Get();
    const FString Capability = TEXT("material.add_material_node");
    const FString Minted = Ledger.Mint(TEXT("material.create_material"));
    const FString Guid = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
    TestTrue(TEXT("a nonce begins with this run's mark"), Minted.Len() == 45 && Minted[8] == TEXT('-'));

    TestTrue(TEXT("no nonce says so"), Ledger.WhyNotIssued(FString(), Capability).Contains(TEXT("no nonce")));
    TestTrue(TEXT("another capability's nonce names it"),
        Ledger.WhyNotIssued(Minted, Capability).Contains(TEXT("minted for 'material.create_material'")));
    // Another run's mark: what a grant from before a restart looks like (this run's mark is never 0badc0de's twice).
    const FString Mark = Minted.Left(8).Equals(TEXT("0badc0de")) ? FString(TEXT("0badc0df")) : FString(TEXT("0badc0de"));
    TestTrue(TEXT("a nonce of an earlier editor run says the editor restarted"),
        Ledger.WhyNotIssued(Mark + TEXT("-") + Guid, Capability).Contains(TEXT("before the editor last started")));
    TestTrue(TEXT("this run's mark on a nonce it does not hold says so"),
        Ledger.WhyNotIssued(Minted.Left(9) + Guid, Capability).Contains(TEXT("no longer held")));
    TestTrue(TEXT("a bare GUID was never minted here"), Ledger.WhyNotIssued(Guid, Capability).Contains(TEXT("never minted")));

    TestEqual(TEXT("control: the minted nonce is accepted for its own capability"),
        Ledger.Consume(Minted, TEXT("material.create_material"), true), EMcpConsentNonce::Accepted);
    return true;
}
#endif
