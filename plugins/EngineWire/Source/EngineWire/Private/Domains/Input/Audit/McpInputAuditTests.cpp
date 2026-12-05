// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Input/Audit/McpInputAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpInputAuditTest, "EngineWire.Input.Audit",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpInputAudit::FBinding Bind(int32 Context, int32 Action, const TCHAR* Key, const TCHAR* Triggers = TEXT(""), int32 Chord = INDEX_NONE)
{
    McpInputAudit::FBinding Binding;
    Binding.Context = Context;
    Binding.Action = Action;
    Binding.Key = Key;
    Binding.Triggers = Triggers;
    Binding.Chord = Chord;
    Binding.bGamepad = FString(Key).StartsWith(TEXT("Gamepad"));
    return Binding;
}

int32 Count(const TArray<McpInputAudit::FIssue>& Issues, const TCHAR* Kind)
{
    return Issues.FilterByPredicate([Kind](const McpInputAudit::FIssue& Issue) { return Issue.Kind == Kind; }).Num();
}

const McpInputAudit::FIssue* Find(const TArray<McpInputAudit::FIssue>& Issues, const TCHAR* Kind)
{
    return Issues.FindByPredicate([Kind](const McpInputAudit::FIssue& Issue) { return Issue.Kind == Kind; });
}
} // namespace

// Known answers. Contexts 0 Default and 1 Vehicle; actions 0 Jump, 1 Interact, 2 Shift, 3 Sprint, 4 Dodge, 5 Drive,
// 6 Fire, 7 Throw. In Default, Q fires both Fire and Throw (a clash), R tells them apart by tap and hold (a split), E
// drives Interact and, chorded with Shift, Dodge (no clash), and G throws only while Sprint fires, which nothing maps
// (a broken chord). Vehicle over Default (priority 1 over 0) takes Space for Drive: Jump is shadowed; added at equal
// priority it is a tie. Jump and Interact share a player-mappable name. Fire alone has a gamepad button.
bool FMcpInputAuditTest::RunTest(const FString& Parameters)
{
    using namespace McpInputAudit;
    (void)Parameters;
    FProblem Problem;
    Problem.Contexts = {TEXT("Default"), TEXT("Vehicle")};
    Problem.Actions = {TEXT("Jump"), TEXT("Interact"), TEXT("Shift"), TEXT("Sprint"), TEXT("Dodge"), TEXT("Drive"), TEXT("Fire"), TEXT("Throw")};
    Problem.Consumes.Init(true, Problem.Actions.Num());
    Problem.Bindings = {Bind(0, 0, TEXT("SpaceBar")), Bind(0, 1, TEXT("E")), Bind(0, 4, TEXT("E"), TEXT(""), 2), Bind(0, 2, TEXT("LeftShift")),
                        Bind(0, 6, TEXT("Q")), Bind(0, 7, TEXT("Q")), Bind(0, 6, TEXT("R"), TEXT("Tap")), Bind(0, 7, TEXT("R"), TEXT("Hold")),
                        Bind(0, 7, TEXT("G"), TEXT(""), 3), Bind(1, 5, TEXT("SpaceBar")), Bind(0, 6, TEXT("Gamepad_RightTrigger"))};
    Problem.Bindings[0].MappableName = TEXT("Jump");
    Problem.Bindings[1].MappableName = TEXT("Jump");
    Problem.Sets = {{{0, 0}, {1, 1}}};
    const TArray<FIssue> Issues = Audit(Problem);

    const FIssue* Clash = Find(Issues, TEXT("clash"));
    TestTrue(TEXT("Q clashes Fire and Throw, and nothing else clashes"), Count(Issues, TEXT("clash")) == 1 && Clash->Key == TEXT("Q") && Clash->Actions == TArray<int32>({6, 7}));
    TestTrue(TEXT("R is a trigger split"), Count(Issues, TEXT("trigger_split")) == 1 && Find(Issues, TEXT("trigger_split"))->Key == TEXT("R"));
    const FIssue* Shadow = Find(Issues, TEXT("shadowed"));
    TestTrue(TEXT("Drive shadows Jump on Space"), Count(Issues, TEXT("shadowed")) == 1 && Shadow->Key == TEXT("SpaceBar") && Shadow->Actions == TArray<int32>({0, 5}));
    TestTrue(TEXT("G's chord on Sprint is broken"), Count(Issues, TEXT("broken_chord")) == 1 && Find(Issues, TEXT("broken_chord"))->Actions == TArray<int32>({7}));
    TestTrue(TEXT("Jump and Interact share a name"), Count(Issues, TEXT("duplicate_name")) == 1);
    TestTrue(TEXT("every mapped action but Fire lacks a gamepad button"), Count(Issues, TEXT("no_gamepad")) == 6 && Count(Issues, TEXT("tie")) == 0);

    Problem.Sets = {{{0, 0}, {1, 0}}};
    const TArray<FIssue> Even = Audit(Problem);
    TestTrue(TEXT("at equal priority Space is a tie, not a shadow"), Count(Even, TEXT("tie")) == 1 && Count(Even, TEXT("shadowed")) == 0);

    Problem.Consumes[5] = false;
    Problem.Sets = {{{0, 0}, {1, 1}}};
    TestTrue(TEXT("a Drive that does not consume shadows nothing"), Count(Audit(Problem), TEXT("shadowed")) == 0);
    TestTrue(TEXT("splits and gamepad gaps are notes"), !IsDefect(TEXT("trigger_split")) && !IsDefect(TEXT("no_gamepad")) && IsDefect(TEXT("clash")));
    return true;
}
#endif
