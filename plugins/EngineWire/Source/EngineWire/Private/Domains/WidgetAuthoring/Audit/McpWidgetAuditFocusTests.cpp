#include "Domains/WidgetAuthoring/Audit/McpWidgetAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWidgetAuditFocusTest, "EngineWire.WidgetAuthoring.AuditFocus",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Row (a panel over the top band) holding buttons A, B, C left to right, and D alone at the bottom right.
TArray<McpWidgetAudit::FItem> Menu()
{
    using namespace McpWidgetAudit;
    TArray<FItem> Items;
    auto Add = [&Items](const TCHAR* Name, double X0, double Y0, double X1, double Y1, bool bFocusable)
    {
        FItem& Item = Items.AddDefaulted_GetRef();
        Item.Name = Name;
        Item.Kind = bFocusable ? EKind::Interactive : EKind::Panel;
        Item.Rect = FBox2D(FVector2D(X0, Y0), FVector2D(X1, Y1));
        Item.bFocusable = bFocusable;
        Item.Ancestors = bFocusable ? TArray<int32>({0}) : TArray<int32>();
    };
    Add(TEXT("Row"), 0, 0, 400, 60, false);
    Add(TEXT("A"), 10, 10, 100, 50, true);
    Add(TEXT("B"), 110, 10, 200, 50, true);
    Add(TEXT("C"), 210, 10, 300, 50, true);
    return Items;
}

int32 Count(const TArray<McpWidgetAudit::FFinding>& Findings, const TCHAR* Kind)
{
    return Findings.FilterByPredicate([Kind](const McpWidgetAudit::FFinding& Finding) { return Finding.Kind == Kind; }).Num();
}
} // namespace

// Known answers on a 1000 x 500 screen. A, B and C in a row reach each other left and right: nothing found. D, alone at
// the bottom right, is in no row or column with them: no navigation reaches it. C's left set to Stop and nothing above
// or below it: once focus gets there (right, right) A and B are out of reach, one trap at C. Row set to Wrap rightward
// brings focus from C back round to A. A custom rule leaves focus unmodelled.
bool FMcpWidgetAuditFocusTest::RunTest(const FString& Parameters)
{
    using namespace McpWidgetAudit;
    (void)Parameters;
    const FIntPoint Screen(1000, 500);
    TArray<FFinding> Sound;
    TestTrue(TEXT("a plain row: checked, nothing found"), CheckFocus(Menu(), Screen, Sound) && Sound.Num() == 0);

    TArray<FItem> Lonely = Menu();
    FItem& D = Lonely.AddDefaulted_GetRef();
    D.Name = TEXT("D");
    D.Rect = FBox2D(FVector2D(800, 400), FVector2D(900, 450));
    D.bFocusable = true;
    TArray<FFinding> Unreached;
    CheckFocus(Lonely, Screen, Unreached);
    TestTrue(TEXT("D is unreachable"), Count(Unreached, TEXT("unreachable_focus")) == 1 && Unreached[0].Widget == TEXT("D"));

    TArray<FItem> Stuck = Menu();
    Stuck[3].Nav[0] = TEXT("stop");
    TArray<FFinding> Trapped;
    CheckFocus(Stuck, Screen, Trapped);
    TestTrue(TEXT("one trap, at C, after right, right"), Count(Trapped, TEXT("focus_trap")) == 1 && Trapped[0].Widget == TEXT("C") &&
             Trapped[0].Detail.Contains(TEXT("right to B, right to C")));

    TArray<FItem> Round = Stuck;
    Round[0].Nav[1] = TEXT("wrap");
    TArray<FFinding> Wrapped;
    CheckFocus(Round, Screen, Wrapped);
    TestTrue(TEXT("wrapping right from C comes back to A: no trap"), Count(Wrapped, TEXT("focus_trap")) == 0);

    TArray<FItem> Custom = Menu();
    Custom[2].Nav[3] = TEXT("custom");
    TArray<FFinding> Unknown;
    TestFalse(TEXT("a custom rule is not modelled"), CheckFocus(Custom, Screen, Unknown));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
