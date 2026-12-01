// Copyright (c) 2025 EngineWire Contributors
//
// logged in assertions: counted over the call's window, repeats included, compared as a number, combined by not, and,
// or like any clause; inPlay outside the running game is deferred to the call's Play test, and a held side of and does
// not hide that.

#include "Domains/Debug/Contracts/McpContracts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/Log/McpLogHistory.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpContractsLoggedTest, "EngineWire.Debug.Contracts.Logged",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpContractsLoggedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Mark = FString::Printf(TEXT("MCP_LOGGED_PROBE_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    const auto Verdict = [this](const FString& Text) {
        TSharedPtr<McpPratt::FNode> Root;
        FString Error;
        TestTrue(FString::Printf(TEXT("'%s' parses (%s)"), *Text, *Error), McpPratt::Parse(Text, Root, Error));
        return McpContracts::Judge(Root, nullptr, nullptr).Verdict;
    };
    TestEqual(TEXT("outside a call's window logged cannot be read"), Verdict(FString::Printf(TEXT("logged %s"), *Mark)), FString(TEXT("unknown")));
    {
        const McpContracts::FLogWindow Window(FMcpLogHistory::Now());
        TestEqual(TEXT("nothing logged yet"), Verdict(FString::Printf(TEXT("logged %s"), *Mark)), FString(TEXT("failed")));
        const FName Category(TEXT("LogMcpLoggedProbe"));
        FMcpLogHistory::Get().Serialize(*FString::Printf(TEXT("before %s=179 after"), *Mark), ELogVerbosity::Log, Category);
        TestEqual(TEXT("logged once, inside a longer line"), Verdict(FString::Printf(TEXT("logged \"%s=179\""), *Mark)), FString(TEXT("ok")));
        TestEqual(TEXT("exactly once"), Verdict(FString::Printf(TEXT("logged \"%s=179\" == 1"), *Mark)), FString(TEXT("ok")));
        TestEqual(TEXT("not another total"), Verdict(FString::Printf(TEXT("logged \"%s=12\""), *Mark)), FString(TEXT("failed")));
        FMcpLogHistory::Get().Serialize(*FString::Printf(TEXT("before %s=179 after"), *Mark), ELogVerbosity::Log, Category);
        TestEqual(TEXT("a repeat counts"), Verdict(FString::Printf(TEXT("logged \"%s=179\" == 1"), *Mark)), FString(TEXT("failed")));
        TestEqual(TEXT("twice is in 2..3"), Verdict(FString::Printf(TEXT("logged \"%s=179\" in 2..3"), *Mark)), FString(TEXT("ok")));
        // not, and, or over logged combine the counts' verdicts like any other clause's.
        TestEqual(TEXT("not logged what was not logged"), Verdict(FString::Printf(TEXT("not logged %s_none"), *Mark)), FString(TEXT("ok")));
        TestEqual(TEXT("not logged what was logged"), Verdict(FString::Printf(TEXT("not logged \"%s=179\""), *Mark)), FString(TEXT("failed")));
        TestEqual(TEXT("logged A and logged B, B missing"), Verdict(FString::Printf(TEXT("logged \"%s=179\" and logged %s_none"), *Mark, *Mark)),
                  FString(TEXT("failed")));
        TestEqual(TEXT("logged A and a count of A"), Verdict(FString::Printf(TEXT("logged \"%s=179\" and logged \"%s=179\" == 2"), *Mark, *Mark)),
                  FString(TEXT("ok")));
        TestEqual(TEXT("logged A or logged B, A missing"), Verdict(FString::Printf(TEXT("logged %s_none or logged \"%s=179\""), *Mark, *Mark)),
                  FString(TEXT("ok")));
        TestEqual(TEXT("logged A or logged B, both missing"), Verdict(FString::Printf(TEXT("logged %s_none or logged %s_other"), *Mark, *Mark)),
                  FString(TEXT("failed")));
        TestEqual(TEXT("a held side does not hide a deferred one"),
                  Verdict(FString::Printf(TEXT("inPlay Lamp exists and logged \"%s=179\""), *Mark)), FString(TEXT("deferred")));
        TestEqual(TEXT("a deferred side does not hide a failed one"),
                  Verdict(FString::Printf(TEXT("inPlay Lamp exists and logged %s_none"), *Mark)), FString(TEXT("failed")));
        TestEqual(TEXT("or with a deferred side and a false one is deferred"),
                  Verdict(FString::Printf(TEXT("logged %s_none or inPlay Lamp exists"), *Mark)), FString(TEXT("deferred")));
    }
    {
        const McpContracts::FLogWindow Window(FMcpLogHistory::Now() + 1000.0);
        TestEqual(TEXT("lines before the window are not counted"), Verdict(FString::Printf(TEXT("logged %s"), *Mark)), FString(TEXT("failed")));
    }
    TestEqual(TEXT("inPlay outside the running game is deferred"), Verdict(TEXT("inPlay Lamp exists")), FString(TEXT("deferred")));
    TestEqual(TEXT("deferred survives and"), Verdict(FString::Printf(TEXT("inPlay Lamp exists and not logged %s_none"), *Mark)),
              FString(TEXT("unknown")));
    return true;
}
#endif
