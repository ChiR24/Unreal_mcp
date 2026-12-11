// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the miner's read-back and line rules: a read-back of a value the call did not write is no claim; a
// line takes three distinct x, never fits a flag, and a count's line has whole steps; a constant that holds where a
// request value is not sent is not cancelled by the read-back of that value where it is.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"
#include "Domains/Debug/WriteContracts/Tests/McpWriteMineRuleHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteUnwrittenReadBackTest, "EngineWire.Debug.WriteContracts.UnwrittenReadBack",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteUnwrittenReadBackTest::RunTest(const FString& Parameters)
{
    using namespace McpWriteContracts;
    using namespace McpWriteContracts::RuleTests;
    (void)Parameters;
    // set_font on text blocks whose Text already read the widget's name: the call wrote the font, not the text.
    enum class EBefore : uint8 { Same, Other, NumbersOnly };
    const auto Fonts = [](EBefore Before) {
        TArray<FStoredSample> Out;
        for (int32 I = 0; I < 10; ++I)
        {
            FStoredSample& Sample = Out.AddDefaulted_GetRef();
            Sample.Run = FString::Printf(TEXT("run%d"), I % 2);
            Sample.Signature = 300 + I;
            Sample.NamedSignature = Sample.Signature;
            const FString Name = FString::Printf(TEXT("Label%d"), I);
            Sample.Vars.Add(TEXT("in.slotName"), RuleStr(Name));
            Sample.Vars.Add(TEXT("in.size"), RuleNum(10 + I));
            Sample.Vars.Add(TEXT("@in.slotName/@exists"), RuleFlag(true));
            FStoredObject& Text = Sample.Objects.AddDefaulted_GetRef();
            Text.Key = TEXT("@in.slotName");
            Text.Path = TEXT("/Game/UI/WBP.WBP:WidgetTree.") + Name;
            Text.bHasPre = true;
            Text.bPreAll = Before != EBefore::NumbersOnly; // older traces kept the numbers only
            Text.Pre.Add(TEXT("Text"), RuleStr(Before == EBefore::Same ? Name : FString()));
            Text.Set.Add(TEXT("Text"), RuleStr(Name));
        }
        return Out;
    };
    for (const EBefore Before : {EBefore::Same, EBefore::Other, EBefore::NumbersOnly})
    {
        const TArray<FStoredSample> Samples = Fonts(Before);
        TArray<FContract> Mined;
        MineScope(FString(), RulePointers(Samples), 0.01, Mined);
        TestEqual(Before == EBefore::Same ? TEXT("a text every call found already reading the name is no read-back")
                  : Before == EBefore::Other ? TEXT("a text the calls moved to the name is")
                  : TEXT("a trace that cannot tell what the text read before proves no write"),
                  RuleHas(Mined, TEXT("equal"), TEXT("@in.slotName/Text"), TEXT("in.slotName")), Before == EBefore::Other);
    }
    {
        // A binding read at [0] over sequences that held one or two: another element each time, no read-back.
        TArray<FStoredSample> Bindings = Fonts(EBefore::Other);
        for (int32 I = 0; I < Bindings.Num(); ++I)
        {
            FStoredObject& Object = Bindings[I].Objects[0];
            Object.Set.Add(TEXT("Possessables[0].Name"), RuleStr(FString::Printf(TEXT("Label%d"), I)));
            Object.Set.Add(TEXT("Possessables#"), RuleNum(1 + I % 2));
        }
        TArray<FContract> Mined;
        MineScope(FString(), RulePointers(Bindings), 0.01, Mined);
        TestFalse(TEXT("an element by position over lists of other lengths"), RuleHas(Mined, TEXT("equal"), TEXT("@in.slotName/Possessables[0].Name"), TEXT("in.slotName")));
        TestTrue(TEXT("the moved text beside it is still kept"), RuleHas(Mined, TEXT("equal"), TEXT("@in.slotName/Text"), TEXT("in.slotName")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteLinearSupportTest, "EngineWire.Debug.WriteContracts.LinearSupport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteLinearSupportTest::RunTest(const FString& Parameters)
{
    using namespace McpWriteContracts;
    using namespace McpWriteContracts::RuleTests;
    (void)Parameters;
    const auto Counts = [](int32 DistinctX) {
        TArray<FStoredSample> Out;
        for (int32 I = 0; I < 12; ++I)
        {
            FStoredSample& Sample = Out.AddDefaulted_GetRef();
            Sample.Run = FString::Printf(TEXT("run%d"), I % 2);
            Sample.Signature = 100 + I;
            Sample.NamedSignature = Sample.Signature;
            const int32 X = 1 + I % DistinctX;
            Sample.Vars.Add(TEXT("in.name"), RuleStr(FString::Printf(TEXT("A%d"), I)));
            Sample.Vars.Add(TEXT("in.points#"), RuleNum(X));
            Sample.Vars.Add(TEXT("@touch/added#"), RuleNum(2 * X + 1));
            // saved = 2 - x over x in {1, 2}: a flag on a line through two points
            Sample.Vars.Add(TEXT("out.saved"), RuleFlag(X == 1));
        }
        return Out;
    };
    {
        const TArray<FStoredSample> Two = Counts(2);
        TArray<FContract> Mined;
        MineScope(FString(), RulePointers(Two), 0.01, Mined);
        TestFalse(TEXT("two distinct x fit any line: none is kept"), RuleHas(Mined, TEXT("linear"), TEXT("@touch/added#"), TEXT("in.points#")));
        // With two x the flag is refused twice over (a flag is no amount, and two x test no line); with three it cannot
        // lie on a sloped line at all, so this is the case that ever fitted one.
        TestFalse(TEXT("a flag is never fitted to a line"), RuleHas(Mined, TEXT("linear"), TEXT("out.saved")));
    }
    {
        const TArray<FStoredSample> Three = Counts(3);
        TArray<FContract> Mined;
        MineScope(FString(), RulePointers(Three), 0.01, Mined);
        const FContract* Line = Mined.FindByPredicate([](const FContract& C) { return C.Kind == TEXT("linear") && C.Var == TEXT("@touch/added#") && C.Other == TEXT("in.points#"); });
        TestTrue(TEXT("three distinct x on the line: kept"), Line && FMath::IsNearlyEqual(Line->A, 2.0) && FMath::IsNearlyEqual(Line->B, 1.0));
    }
    {
        // A node count that rises one per 300 units of the position each node was placed at: a layout, not a count rule.
        TArray<FStoredSample> Placed = Counts(3);
        for (int32 I = 0; I < Placed.Num(); ++I)
        {
            const int32 X = I % 3;
            Placed[I].Vars.Add(TEXT("in.positionX"), RuleNum(300 * X));
            Placed[I].Vars.Add(TEXT("@touch/modified#"), RuleNum(2 + X));
        }
        TArray<FContract> Mined;
        MineScope(FString(), RulePointers(Placed), 0.01, Mined);
        TestFalse(TEXT("a count is no fraction of a position"), RuleHas(Mined, TEXT("linear"), TEXT("@touch/modified#"), TEXT("in.positionX")));
        TestTrue(TEXT("a count a whole step per element sent stays"), RuleHas(Mined, TEXT("linear"), TEXT("@touch/modified#"), TEXT("in.points#")));
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteNotSentConstantTest, "EngineWire.Debug.WriteContracts.NotSentConstant",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpWriteNotSentConstantTest::RunTest(const FString& Parameters)
{
    using namespace McpWriteContracts;
    using namespace McpWriteContracts::RuleTests;
    (void)Parameters;
    // A widget's anchor reads back the anchors sent; where none are sent the panel fills the canvas (anchor 1). The
    // read-back does not say the fill: the constant guarded on the anchors not being sent stays.
    const TCHAR* Anchor = TEXT("@in.tree.name/Slot.LayoutData.Anchors.Maximum.Y");
    FContract ReadBack;
    ReadBack.Kind = TEXT("equal");
    ReadBack.Var = Anchor;
    ReadBack.Other = TEXT("in.tree.slot.anchors[1]");
    FContract Fill;
    Fill.Kind = TEXT("const");
    Fill.Var = Anchor;
    Fill.Value = MakeShared<FJsonValueNumber>(1);
    Fill.Guard = TEXT("@in.widgetPath/pre/WidgetTree.RootWidget.Slots#");
    Fill.GuardValue = MakeShared<FJsonValueNumber>(0);
    Fill.AndGuard = FString::Join(TArray<FString>{TEXT("in.positionX"), TEXT("in.tree.slot.alignment#")}, GuardSeparator);
    Fill.AndGuardValue = MakeShared<FJsonValueNull>();
    TestFalse(TEXT("a constant where the read-back's request object is not sent is not implied"), Mining::Implied(Fill, {ReadBack, Fill}));

    FContract Colour = Fill;
    Colour.AndGuard = TEXT("in.tree.color#");
    TestTrue(TEXT("a constant whose not-sent guard is another request object is the read-back's constancy"), Mining::Implied(Colour, {ReadBack, Colour}));
    FContract Plain = Fill;
    Plain.AndGuard.Reset();
    Plain.AndGuardValue.Reset();
    TestTrue(TEXT("and so is one with no not-sent guard"), Mining::Implied(Plain, {ReadBack, Plain}));

    TestTrue(TEXT("a field of the same request object is covered"), Mining::NotSentCovers(TEXT("in.tree.slot.alignment#"), MakeShared<FJsonValueNull>(), TEXT("in.tree.slot.anchors[1]")));
    TestTrue(TEXT("an element of the field is covered"), Mining::NotSentCovers(TEXT("in.sizes#"), MakeShared<FJsonValueNull>(), TEXT("in.sizes[0]")));
    TestFalse(TEXT("a top-level field covers only itself"), Mining::NotSentCovers(TEXT("in.positionX"), MakeShared<FJsonValueNull>(), TEXT("in.positionY")));
    TestFalse(TEXT("a guard on a value is no not-sent guard"), Mining::NotSentCovers(TEXT("in.tree.slot.anchors[1]"), MakeShared<FJsonValueNumber>(0), TEXT("in.tree.slot.anchors[1]")));
    return true;
}

#endif
