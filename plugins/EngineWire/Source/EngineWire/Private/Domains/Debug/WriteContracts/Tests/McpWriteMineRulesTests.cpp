// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the miner's rules against fixture-made claims (fold 1's false alarms): a reply none of a claim's
// runs gave (the asset already there, nothing touched) is not judged by it; a constant on an object's state takes two
// runs and requests that differ by more than the name made up for the new object; a read-back of a value the call did
// not write is no claim; and a line takes three distinct x and never fits a flag.

#include "Domains/Debug/WriteContracts/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
using namespace McpWriteContracts;

TSharedPtr<FJsonValue> RuleNum(double V) { return MakeShared<FJsonValueNumber>(V); }
TSharedPtr<FJsonValue> RuleStr(const FString& V) { return MakeShared<FJsonValueString>(V); }
TSharedPtr<FJsonValue> RuleFlag(bool V) { return MakeShared<FJsonValueBoolean>(V); }

TArray<const FStoredSample*> RulePointers(const TArray<FStoredSample>& Samples)
{
    TArray<const FStoredSample*> Out;
    for (const FStoredSample& Sample : Samples) Out.Add(&Sample);
    return Out;
}

bool RuleHas(const TArray<FContract>& All, const TCHAR* Kind, const TCHAR* Var, const TCHAR* Other = nullptr)
{
    return All.ContainsByPredicate([&](const FContract& C) { return C.Kind == Kind && C.Var == Var && (!Other || C.Other == Other); });
}

void RuleJournal(FFlat& Vars, int32 AddedAssets, int32 Saved)
{
    Vars.Add(TEXT("@touch/added#"), RuleNum(0));
    Vars.Add(TEXT("@touch/addedAssets#"), RuleNum(AddedAssets));
    Vars.Add(TEXT("@touch/modified#"), RuleNum(0));
    Vars.Add(TEXT("@touch/deleted#"), RuleNum(0));
    Vars.Add(TEXT("@touch/saved#"), RuleNum(Saved));
}

bool RuleShapeNames(const TSharedRef<FJsonValue>& Shape, const TCHAR* Name)
{
    return Shape->AsArray().ContainsByPredicate([Name](const TSharedPtr<FJsonValue>& V) { return V->AsString() == Name; });
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteNoOpReplyTest, "EngineWire.Debug.WriteContracts.NoOpReply",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteNoOpReplyTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    // Every driver call made a new level and saved it; the suite's repeat found it there and touched nothing.
    TArray<FStoredSample> Samples;
    for (int32 I = 0; I < 6; ++I)
    {
        FStoredSample& Sample = Samples.AddDefaulted_GetRef();
        Sample.Vars.Add(TEXT("in.levelPath"), RuleStr(FString::Printf(TEXT("/Game/Maps/L_%d"), I)));
        Sample.Vars.Add(TEXT("in.loadAfterCreate"), RuleFlag(true));
        Sample.Vars.Add(TEXT("out.success"), RuleFlag(true));
        Sample.Vars.Add(TEXT("out.ledger.entries#"), RuleNum(1));
        Sample.Vars.Add(TEXT("out.existsAfter"), RuleFlag(true));
        Sample.Vars.Add(TEXT("out.alreadyExisted"), RuleFlag(false));
        RuleJournal(Sample.Vars, 1, 1);
        Sample.SentValue = SentOf(Sample.Vars);
        Sample.RepliedValue = RepliedOf(Sample.Vars);
    }
    const TSharedRef<FJsonValue> Made = RepliedOf(Samples[0].Vars);
    TestTrue(TEXT("a top-level flag is part of the reply's shape at its value"), RuleShapeNames(Made, TEXT("out.alreadyExisted=false")) && RuleShapeNames(Made, TEXT("out.existsAfter=true")));
    TestFalse(TEXT("the envelope is the funnel's, not the handler's branch"), RuleShapeNames(Made, TEXT("out.success=true")) || RuleShapeNames(Made, TEXT("out.ledger")));
    TestFalse(TEXT("a call that touched something is not quiet"), RuleShapeNames(Made, QuietReply));

    FContract Saved;
    Saved.Kind = TEXT("const");
    Saved.Var = TEXT("@touch/saved#");
    Saved.Value = RuleNum(1);
    Mining::AssignDomain(TArray<FString>(), RulePointers(Samples), Saved);
    TestTrue(TEXT("the support's replies are kept"), Saved.bReplied && Saved.Replied.Contains(TEXT("out.alreadyExisted=false")) && !Saved.Replied.Contains(QuietReply));

    FFlat Repeat = Samples[0].Vars;
    Repeat.Remove(TEXT("out.existsAfter"));
    Repeat.Add(TEXT("out.alreadyExisted"), RuleFlag(true));
    Repeat.Add(TEXT("out.exists"), RuleFlag(true));
    RuleJournal(Repeat, 0, 0);
    Repeat.Add(SentVar, SentOf(Repeat));
    Repeat.Add(RepliedVar, RepliedOf(Repeat));
    TestTrue(TEXT("the create that found the level there: another branch, not judged"), Holds(Saved, Repeat) == EHolds::NotApplicable);

    FFlat Unsaved = Samples[0].Vars;
    RuleJournal(Unsaved, 1, 0);
    Unsaved.Add(SentVar, SentOf(Unsaved));
    Unsaved.Add(RepliedVar, RepliedOf(Unsaved));
    TestTrue(TEXT("the same answer with nothing saved: judged, and broken"), Holds(Saved, Unsaved) == EHolds::No);

    // A newer build's reply that names one more thing (the level actors it reused) is the same branch: still judged.
    FFlat Grown = Samples[0].Vars;
    RuleJournal(Grown, 1, 0);
    Grown.Add(TEXT("out.reusedLevelActors[0]"), RuleStr(TEXT("SkyLight")));
    Grown.Add(SentVar, SentOf(Grown));
    Grown.Add(RepliedVar, RepliedOf(Grown));
    TestTrue(TEXT("a reply grown by a field: judged, and broken"), Holds(Saved, Grown) == EHolds::No);

    FFlat Quiet = Samples[0].Vars;
    RuleJournal(Quiet, 0, 0);
    Quiet.Add(SentVar, SentOf(Quiet));
    Quiet.Add(RepliedVar, RepliedOf(Quiet));
    TestTrue(TEXT("a journal with nothing in it, which no supporting run had: not judged"), Holds(Saved, Quiet) == EHolds::NotApplicable);

    FContract Older = Saved;
    Older.bReplied = false;
    Older.Replied.Reset();
    TestTrue(TEXT("a contract mined before reply shapes judges every reply, as it did"), Holds(Older, Repeat) == EHolds::No);
    FContract RoundTrip;
    TestTrue(TEXT("the reply shapes survive the file form"), ContractFromJson(ContractToJson(Saved), RoundTrip) && RoundTrip.bReplied &&
             RoundTrip.Replied == Saved.Replied && Holds(RoundTrip, Repeat) == EHolds::NotApplicable);
    FContract Unshaped;
    TestTrue(TEXT("and a file without them reads none"), ContractFromJson(ContractToJson(Older), Unshaped) && !Unshaped.bReplied);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteFixtureConstantTest, "EngineWire.Debug.WriteContracts.FixtureConstant",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteFixtureConstantTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    // Sixteen trees, each made new under a made-up name, all given the fixture's one blackboard.
    const auto Trees = [](int32 Runs, bool bOnlyNames) {
        TArray<FStoredSample> Out;
        for (int32 I = 0; I < 16; ++I)
        {
            FStoredSample& Sample = Out.AddDefaulted_GetRef();
            Sample.Run = FString::Printf(TEXT("run%d"), I % Runs);
            Sample.Vars.Add(TEXT("in.name"), RuleStr(FString::Printf(TEXT("BT_%d"), I)));
            Sample.Vars.Add(TEXT("in.rootType"), RuleStr(bOnlyNames ? TEXT("Selector") : I % 2 ? TEXT("Selector") : TEXT("Sequence")));
            Sample.Vars.Add(TEXT("in.tickInterval"), RuleNum(bOnlyNames ? 0.5 : 0.1 * (I + 1)));
            Sample.Vars.Add(TEXT("@in.name/@exists"), RuleFlag(true)); // a claim on an object holds only where it is there
            FStoredObject& Tree = Sample.Objects.AddDefaulted_GetRef();
            Tree.Key = TEXT("@in.name");
            Tree.Path = FString::Printf(TEXT("/Game/AI/BT_%d.BT_%d"), I, I);
            Tree.Set.Add(TEXT("BlackboardAsset"), RuleStr(TEXT("/Game/AI/BB_Soldier.BB_Soldier")));
            Sample.Signature = Mining::SignatureOf(Sample.Vars, Mining::MadeUpNames(Sample));
            Sample.NamedSignature = Mining::SignatureOf(Sample.Vars, TSet<FString>());
        }
        return Out;
    };
    {
        const TArray<FStoredSample> One = Trees(1, false);
        TArray<FContract> Mined;
        MineScope(FString(), RulePointers(One), 0.01, Mined);
        TestFalse(TEXT("one run: the blackboard is its fixture's"), RuleHas(Mined, TEXT("const"), TEXT("@in.name/BlackboardAsset")));
    }
    {
        const TArray<FStoredSample> Names = Trees(2, true);
        TestTrue(TEXT("a name made up for the new object is left out of the signature"), Names[0].Signature == Names[1].Signature);
        TArray<FContract> Mined;
        MineScope(FString(), RulePointers(Names), 0.01, Mined);
        TestFalse(TEXT("requests that differ only by that name are one request"), RuleHas(Mined, TEXT("const"), TEXT("@in.name/BlackboardAsset")));
    }
    {
        const TArray<FStoredSample> Varied = Trees(2, false);
        TArray<FContract> Mined;
        MineScope(FString(), RulePointers(Varied), 0.01, Mined);
        TestTrue(TEXT("two runs over varied requests: kept"), RuleHas(Mined, TEXT("const"), TEXT("@in.name/BlackboardAsset")));
    }
    {
        // What the call writes into each object it makes (a sun's mobility) is seen anew in every new object, though the
        // requests differ only by the name: one run of such calls establishes it, unlike a reference the fixture lends.
        TArray<FStoredSample> Suns = Trees(1, true);
        for (FStoredSample& Sample : Suns) Sample.Objects[0].Set.Add(TEXT("Mobility"), RuleStr(TEXT("Movable")));
        TArray<FContract> Mined;
        MineScope(FString(), RulePointers(Suns), 0.01, Mined);
        TestTrue(TEXT("a value written into each new object: kept from one run"), RuleHas(Mined, TEXT("const"), TEXT("@in.name/Mobility")));
        TestFalse(TEXT("the fixture's reference beside it: not"), RuleHas(Mined, TEXT("const"), TEXT("@in.name/BlackboardAsset")));
    }
    {
        // A name that found the object there before the call is not made up: the repeat on it is another request.
        TArray<FStoredSample> Again = Trees(2, true);
        Again[1].Vars.Add(TEXT("in.name"), RuleStr(TEXT("BT_0")));
        Again[1].Objects[0].bHasPre = true;
        TestTrue(TEXT("an existing object's name is no made-up name"), Mining::MadeUpNames(Again[1]).Num() == 0 && Mining::MadeUpNames(Again[0]).Contains(TEXT("in.name")));
        TestTrue(TEXT("and stays in the signature"),
                 Mining::SignatureOf(Again[1].Vars, Mining::MadeUpNames(Again[1])) != Mining::SignatureOf(Again[0].Vars, Mining::MadeUpNames(Again[0])));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteUnwrittenReadBackTest, "EngineWire.Debug.WriteContracts.UnwrittenReadBack",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteUnwrittenReadBackTest::RunTest(const FString& Parameters)
{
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
