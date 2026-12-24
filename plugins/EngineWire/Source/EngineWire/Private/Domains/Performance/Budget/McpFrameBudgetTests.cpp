// McpFrameBudgetTests.cpp — what a frame budget run keeps is decided by what its knobs measured together, not by what their
// separate gains promised.

#include "Domains/Performance/Budget/McpFrameBudget.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFrameBudgetTest, "EngineWire.Performance.FrameBudgetKept",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpFrameBudgetTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpFrameBudget::FRun Run;
    Run.BudgetMs = 10.0;
    Run.Chosen = {0};
    TestFalse(TEXT("not measured together yet"), Run.Met() || Run.Keeps());
    Run.ChosenMs = 11.0;
    TestFalse(TEXT("promised, and measured over"), Run.Met() || Run.Keeps());
    Run.ChosenMs = 9.0;
    Run.bReachable = false;
    TestTrue(TEXT("promised too little, and measured within"), Run.Met() && Run.Keeps());
    Run.bDryRun = true;
    TestTrue(TEXT("a dry run meets it and keeps nothing"), Run.Met() && !Run.Keeps());
    return true;
}
#endif
