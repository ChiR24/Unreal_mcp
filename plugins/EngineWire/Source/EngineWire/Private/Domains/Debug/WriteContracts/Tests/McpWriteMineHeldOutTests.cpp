// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the held-out runs: a call that fails two contracts counts once for each of them and once for its
// capability; a value the trace masked reads unknown, never its class default, before the call or after it.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"
#include "Domains/Debug/WriteContracts/Tests/McpWriteMineRuleHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteHeldOutCountsTest, "EngineWire.Debug.WriteContracts.HeldOutCounts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteHeldOutCountsTest::RunTest(const FString& Parameters)
{
    using namespace McpWriteContracts;
    using namespace McpWriteContracts::RuleTests;
    (void)Parameters;
    // Two calls: the first breaks both contracts, in two of its scopes; the second breaks none.
    TMap<FString, Mining::FScopes> HeldOut;
    Mining::FScopes& Scopes = HeldOut.Add(TEXT("cap"));
    for (const TCHAR* Scope : {TEXT(""), TEXT("in.items[*]")})
    {
        for (int32 Call = 1; Call <= 2; ++Call)
        {
            FStoredSample& Sample = Scopes.FindOrAdd(Scope).AddDefaulted_GetRef();
            Sample.Run = TEXT("held");
            Sample.Call = Call;
            Sample.Vars.Add(TEXT("out.a"), RuleNum(Call == 1 ? 2 : 1));
            Sample.Vars.Add(TEXT("out.b"), RuleNum(Call == 1 ? 2 : 1));
        }
    }
    TMap<FString, TArray<FContract>> Mined;
    for (const TCHAR* Scope : {TEXT(""), TEXT("in.items[*]")})
    {
        for (const TCHAR* Var : {TEXT("out.a"), TEXT("out.b")})
        {
            FContract& Contract = Mined.FindOrAdd(TEXT("cap")).AddDefaulted_GetRef();
            Contract.Scope = Scope;
            Contract.Kind = TEXT("const");
            Contract.Var = Var;
            Contract.Value = RuleNum(1);
        }
    }
    FEvaluation Eval;
    Mining::Evaluate(HeldOut, Mined, Eval);
    TestEqual(TEXT("the capability's calls"), Eval.Calls, 2);
    TestEqual(TEXT("the call is flagged once for its capability"), Eval.FlaggedCalls, 1);
    TestEqual(TEXT("each contract fired"), Eval.Fired.Num(), 4);
    for (const FEvaluation::FFired& Fired : Eval.Fired)
    {
        TestEqual(FString::Printf(TEXT("%s counts the failing call once"), *Fired.States), Fired.Calls, 1);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteMaskedUnknownTest, "EngineWire.Debug.WriteContracts.MaskedUnknown",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteMaskedUnknownTest::RunTest(const FString& Parameters)
{
    using namespace McpWriteContracts;
    using namespace McpWriteContracts::RuleTests;
    (void)Parameters;
    // A connection string whose default is empty: the call left a password in it, which the trace masked.
    FFlat Defaults;
    Defaults.Add(TEXT("Connection"), RuleStr(FString()));
    Defaults.Add(TEXT("Port"), RuleNum(80));
    TSharedRef<FJsonObject> Stored = MakeShared<FJsonObject>();
    Stored->SetStringField(TEXT("Connection"), TEXT("host;password=[REDACTED]"));
    FStoredSample Sample;
    FStoredObject& Object = Sample.Objects.AddDefaulted_GetRef();
    Object.Key = TEXT("@in.name");
    Object.Defaults = &Defaults;
    Object.bHasPre = true;
    Object.bPreAll = true;
    Mining::ReadFlat(Stored, Object.Set, &Object.Missing);
    Mining::ReadFlat(Stored, Object.Pre, &Object.PreMasked);
    TestFalse(TEXT("the masked value is not kept"), Object.Set.Contains(TEXT("Connection")));
    TestNull(TEXT("after the call it reads unknown, not the empty default"), Sample.Get(TEXT("@in.name/Connection")));
    TestNull(TEXT("before the call too"), Sample.Get(TEXT("@in.name/pre/Connection")));
    const TSharedPtr<FJsonValue>* Port = Sample.Get(TEXT("@in.name/Port"));
    TestTrue(TEXT("a value left out as the default still reads the default"), Port && (*Port)->AsNumber() == 80);
    const TSharedPtr<FJsonValue>* PrePort = Sample.Get(TEXT("@in.name/pre/Port"));
    TestTrue(TEXT("before the call too"), PrePort && (*PrePort)->AsNumber() == 80);
    return true;
}
#endif
