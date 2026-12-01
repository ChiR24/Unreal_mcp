// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/Linear/McpSimplex.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSimplexTest, "EngineWire.Foundation.Solvers.Simplex",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers. The textbook program max 3x + 5y with x <= 4, 2y <= 12, 3x + 2y <= 18 has its optimum 36 at (2, 6).
// max x + y with x - y <= 0 and nothing else is unbounded. max -x with x <= 1 stays at the origin. A degenerate program
// (bounds of 0, as an economy's balance rows give) with a way to gain: max x + y, -x + y <= 0, x - 2y <= 0, x <= 1 reaches
// 2 at (1, 1); with only rows that cancel (x - y <= 0, y - x <= 0) and max x - y, the best is 0.
bool FMcpSimplexTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpSimplex::FProgram Text;
    Text.Objective = {3, 5};
    Text.Rows = {{1, 0}, {0, 2}, {3, 2}};
    Text.Bounds = {4, 12, 18};
    const McpSimplex::FSolution Best = McpSimplex::Maximize(Text);
    TestTrue(TEXT("textbook: optimal"), Best.Status == McpSimplex::EStatus::Optimal);
    TestTrue(TEXT("36 at (2, 6)"), FMath::IsNearlyEqual(Best.Value, 36.0) && FMath::IsNearlyEqual(Best.X[0], 2.0) && FMath::IsNearlyEqual(Best.X[1], 6.0));

    McpSimplex::FProgram Open;
    Open.Objective = {1, 1};
    Open.Rows = {{1, -1}};
    Open.Bounds = {0};
    TestTrue(TEXT("x - y <= 0 alone: unbounded"), McpSimplex::Maximize(Open).Status == McpSimplex::EStatus::Unbounded);

    McpSimplex::FProgram Stay;
    Stay.Objective = {-1};
    Stay.Rows = {{1}};
    Stay.Bounds = {1};
    const McpSimplex::FSolution Origin = McpSimplex::Maximize(Stay);
    TestTrue(TEXT("max -x stays at the origin"), Origin.Status == McpSimplex::EStatus::Optimal && FMath::IsNearlyZero(Origin.Value));

    McpSimplex::FProgram Gain;
    Gain.Objective = {1, 1};
    Gain.Rows = {{-1, 1}, {1, -2}, {1, 0}};
    Gain.Bounds = {0, 0, 1};
    const McpSimplex::FSolution Up = McpSimplex::Maximize(Gain);
    TestTrue(TEXT("degenerate rows with a gain: 2 at (1, 1)"),
             Up.Status == McpSimplex::EStatus::Optimal && FMath::IsNearlyEqual(Up.Value, 2.0) && FMath::IsNearlyEqual(Up.X[1], 1.0));

    McpSimplex::FProgram Even;
    Even.Objective = {1, -1};
    Even.Rows = {{1, -1}, {-1, 1}};
    Even.Bounds = {0, 0};
    const McpSimplex::FSolution Zero = McpSimplex::Maximize(Even);
    TestTrue(TEXT("rows that cancel: the best is 0"), Zero.Status == McpSimplex::EStatus::Optimal && FMath::IsNearlyZero(Zero.Value));

    McpSimplex::FProgram Bad = Text;
    Bad.Bounds[0] = -1;
    TestTrue(TEXT("a negative bound is invalid"), McpSimplex::Maximize(Bad).Status == McpSimplex::EStatus::Invalid);
    return true;
}
#endif
