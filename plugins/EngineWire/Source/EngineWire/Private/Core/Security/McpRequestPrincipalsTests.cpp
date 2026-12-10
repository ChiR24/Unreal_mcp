// McpRequestPrincipalsTests.cpp — the caller each open call keeps (McpRequestPrincipals.cpp): a call that is still open
// never loses its caller to newer calls; full, the registry refuses the next one instead.

#include "Core/Security/McpPrequeueGate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpRequestPrincipalsTest,
    "EngineWire.Core.Security.RequestPrincipals",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRequestPrincipalsTest::RunTest(const FString& Parameters)
{
    using namespace McpPrequeueGate;
    const FString Tag = FGuid::NewGuid().ToString();
    FMcpCapabilityPrincipal TeamA;
    TeamA.Identity = TEXT("scoped:teama");
    TeamA.AllowedPathPrefixes = {TEXT("/Game/TeamA")};
    FMcpCapabilityPrincipal Other;
    Other.Identity = TEXT("scoped:other");

    const FString Long = Tag + TEXT("-long-running");
    TestTrue(TEXT("a call's caller is kept"), RememberRequestPrincipal(Long, TeamA));
    TArray<FString> Filled;
    while (RememberRequestPrincipal(Tag + FString::Printf(TEXT("-%d"), Filled.Num()), Other))
    {
        Filled.Add(Tag + FString::Printf(TEXT("-%d"), Filled.Num()));
        if (Filled.Num() > 100000)
        {
            break;
        }
    }
    TestTrue(TEXT("the registry fills to a bound"), Filled.Num() > 0 && Filled.Num() <= 100000);
    const FString Refused = Tag + TEXT("-refused");
    FMcpCapabilityPrincipal Found;
    TestFalse(TEXT("full, a new call is refused"), RememberRequestPrincipal(Refused, Other) || FindRequestPrincipal(Refused, Found));
    TestTrue(TEXT("and the open call still has its caller"), FindRequestPrincipal(Long, Found) &&
        Found.Identity == TeamA.Identity && Found.AllowedPathPrefixes == TeamA.AllowedPathPrefixes);
    TestTrue(TEXT("a call already kept is updated in place when full"), RememberRequestPrincipal(Long, TeamA));

    ForgetRequestPrincipal(Filled.Last());
    TestTrue(TEXT("once a call ends, a new one is taken"), RememberRequestPrincipal(Refused, Other));
    ForgetRequestPrincipal(Refused);
    TestFalse(TEXT("a forgotten call has no caller"), FindRequestPrincipal(Refused, Found));
    for (const FString& Id : Filled)
    {
        ForgetRequestPrincipal(Id);
    }
    ForgetRequestPrincipal(Long);
    TestTrue(TEXT("an empty id is never kept, and never refused"), RememberRequestPrincipal(FString(), Other) &&
        !FindRequestPrincipal(FString(), Found));
    return true;
}
#endif
