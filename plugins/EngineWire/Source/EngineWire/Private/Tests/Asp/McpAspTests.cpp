// Copyright (c) 2025 EngineWire Contributors

#include "McpAsp.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAspTest, "EngineWire.ASP.Solve", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: a choice with two answer sets, a constant override, an impossible assumption set whose conflict is
// named, an optimisation whose first model is not the optimum, a program that does not parse, and a search too large
// for its budget.
bool FMcpAspTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpAsp::FRequest Choice;
    Choice.Program = TEXT("#const n=2. a(1..n). 1 { pick(X) : a(X) } 1. #show pick/1.");
    Choice.MaxModels = 0;
    McpAsp::FResult Both = McpAsp::Solve(Choice);
    TestTrue(TEXT("two answer sets"), Both.Outcome == McpAsp::EOutcome::Sat && Both.Models.Num() == 2);
    TestTrue(TEXT("an atom reads as name and arguments"), Both.Models.Num() > 0 && Both.Models[0].Num() == 1 &&
             Both.Models[0][0].Name == TEXT("pick") && Both.Models[0][0].Args.Num() == 1);
    Choice.Constants.Add({TEXT("n"), TEXT("3")});
    TestEqual(TEXT("-c n=3: three"), McpAsp::Solve(Choice).Models.Num(), 3);

    McpAsp::FRequest Rules;
    Rules.Program = TEXT("{ rule(small; big; other) }. x(1..5). :- rule(small), #count{ X : x(X) } > 3. "
                         ":- rule(big), #count{ X : x(X) } < 4. #show rule/1.");
    Rules.Assume = {TEXT("rule(small)"), TEXT("rule(big)"), TEXT("rule(other)")};
    const McpAsp::FResult Conflict = McpAsp::Solve(Rules);
    TestTrue(TEXT("unsat"), Conflict.Outcome == McpAsp::EOutcome::Unsat);
    TestTrue(TEXT("the conflict names small, not other"), Conflict.Core.Contains(TEXT("rule(small)")) && !Conflict.Core.Contains(TEXT("rule(other)")));
    Rules.Assume = {TEXT("rule(big)")};
    TestTrue(TEXT("big alone holds"), McpAsp::Solve(Rules).Outcome == McpAsp::EOutcome::Sat);
    McpAsp::FRequest Underived; // c is in no rule head: unsat at once, and grounding's notes still come back
    Underived.Program = TEXT("a :- b. #show a/0.");
    Underived.Assume = {TEXT("c")};
    const McpAsp::FResult Never = McpAsp::Solve(Underived);
    TestTrue(TEXT("an assumed atom no rule derives: unsat with it as the conflict"), Never.Outcome == McpAsp::EOutcome::Unsat && Never.Core == TArray<FString>{TEXT("c")});
    TestTrue(TEXT("and the warning that b is in no rule head is kept"), Never.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("does not occur in any rule head")); }));

    // The domain heuristic makes every a(X) true in the first model (cost 20); the optimum keeps a(1) alone. With the
    // default MaxModels of 1 the answer is that optimum, proven, not the first model clasp handed over.
    McpAsp::FRequest Least;
    Least.Program = TEXT("{ a(1..20) }. :- not a(1). #minimize { 1,X : a(X) }. #heuristic a(X). [1,true] #show a/1.");
    Least.Options = {TEXT("--heuristic=Domain")};
    const McpAsp::FResult Optimum = McpAsp::Solve(Least);
    TestTrue(TEXT("#minimize: sat, proven optimal, not timed out"), Optimum.Outcome == McpAsp::EOutcome::Sat && Optimum.bOptimal && !Optimum.bTimedOut);
    TestTrue(TEXT("#minimize: better models were found on the way"), Optimum.Models.Num() > 1);
    TestTrue(TEXT("#minimize: the last model is the optimum, a(1) alone"), Optimum.Models.Num() > 0 && Optimum.Models.Last().Num() == 1 &&
             Optimum.Models.Last()[0].Text == TEXT("a(1)"));
    Least.Options.Add(TEXT("--opt-mode=optN"));
    const McpAsp::FResult Enumerated = McpAsp::Solve(Least);
    TestTrue(TEXT("optN: the one optimal model, proven"), Enumerated.bOptimal && Enumerated.Models.Num() > 0 && Enumerated.Models.Last().Num() == 1);
    TestFalse(TEXT("no #minimize: not an optimum"), Both.bOptimal);

    McpAsp::FRequest Broken;
    Broken.Program = TEXT("a :- b(.");
    const McpAsp::FResult Parse = McpAsp::Solve(Broken);
    TestTrue(TEXT("a syntax error is an error with a message"), Parse.Outcome == McpAsp::EOutcome::Error && !Parse.Error.IsEmpty());

    McpAsp::FRequest Pigeons; // 13 pigeons in 12 holes: unsat, but far beyond a 0.2 s search
    Pigeons.Program = TEXT("p(1..13). h(1..12). 1 { in(P,H) : h(H) } 1 :- p(P). :- in(P,H), in(Q,H), P < Q.");
    Pigeons.BudgetSeconds = 0.2;
    TestTrue(TEXT("out of budget: timeout"), McpAsp::Solve(Pigeons).Outcome == McpAsp::EOutcome::Timeout);
    TestEqual(TEXT("quoted"), McpAsp::Quote(TEXT("a\"b\\c")), FString(TEXT("\"a\\\"b\\\\c\"")));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
