// McpPerfBudgetJudgeTests.cpp — a budget measured in part: over is over whatever was left out, and within is not claimed.

#include "Domains/Performance/Manifest/McpPerfBudgets.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/Budget/McpBudgetManifest.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPerfBudgetJudgeTest, "EngineWire.Performance.BudgetVerdicts",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPerfBudgetJudgeTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpPerfBudgets;
    McpBudgetManifest::FResolved Budgets;
    Budgets.Values.Add(TEXT("textureMemoryMB"), McpBudgetManifest::FValue{100.0, TEXT("manifest"), FString()});
    FBudgetRead Read;
    TArray<TSharedPtr<FJsonObject>> Rows;
    // Measured MB (none below 0), and whether a part was left out.
    const auto Row = [&](const TCHAR* Check, double Measured, bool bPart)
    {
        Rows.Add(AuditRow(Check, TEXT("textureMemoryMB"), TEXT("MB"), Budgets));
        if (Measured >= 0.0)
        {
            Judge(Read, Rows.Last(), Measured);
        }
        if (bPart)
        {
            NotMeasured(Read, Rows.Last(), TEXT("2 of the 5 textures have no data built"));
        }
    };
    Row(TEXT("whole"), 50.0, false);
    Row(TEXT("part"), 50.0, true);
    Row(TEXT("part_over"), 150.0, true);
    Row(TEXT("none"), -1.0, true);
    FString Error, Said;
    const bool bJudged = JudgeRows(Read, Rows, Error);
    TestTrue(TEXT("the budget rules load ") + Error, bJudged);
    for (const TSharedPtr<FJsonObject>& Each : Rows)
    {
        Said += Each->GetStringField(TEXT("status")) + TEXT(" ");
    }
    TestEqual(TEXT("whole and within, part and within, part and over, nothing"), Said, FString(TEXT("within not_measured over not_measured ")));
    return true;
}
#endif
