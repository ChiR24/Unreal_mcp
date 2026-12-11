// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the request shape a constant was observed on (FContract::Sent): the support's top-level fields are
// kept, a call that sends one more field is not judged by the constant, the same call without it is, and a relation is
// judged whatever was sent; and a guard's two branches (sent, not sent) and two conditions at once.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
using namespace McpWriteContracts;

TSharedPtr<FJsonValue> Num(double V) { return MakeShared<FJsonValueNumber>(V); }
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteSentTest, "EngineWire.Debug.WriteContracts.Sent",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteSentTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TArray<FStoredSample> Samples;
    for (int32 I = 0; I < 8; ++I)
    {
        FStoredSample& Sample = Samples.AddDefaulted_GetRef();
        Sample.Vars.Add(TEXT("in.name"), MakeShared<FJsonValueString>(FString::Printf(TEXT("V%d"), I)));
        Sample.Vars.Add(TEXT("in.tree.children[0].type"), MakeShared<FJsonValueString>(TEXT("Button")));
        Sample.Vars.Add(TEXT("in.points#"), Num(I + 1));
        Sample.Vars.Add(TEXT("out.exposed"), MakeShared<FJsonValueBoolean>(false));
        Sample.Vars.Add(TEXT("out.count"), Num(I + 1));
        Sample.Signature = 500 + I;
        Sample.NamedSignature = Sample.Signature;
        Sample.SentValue = SentOf(Sample.Vars);
    }
    const TArray<FString> Names = [&Samples]() {
        TArray<FString> Out;
        for (const TSharedPtr<FJsonValue>& Name : Samples[0].SentValue->AsArray()) Out.Add(Name->AsString());
        return Out;
    }();
    TestEqual(TEXT("top-level fields, a family and a nested tree each named once"), FString::Join(Names, TEXT(",")),
              FString(TEXT("in.name,in.points,in.tree")));

    TArray<const FStoredSample*> Pointers;
    for (const FStoredSample& Sample : Samples) Pointers.Add(&Sample);
    FContract Constant;
    Constant.Kind = TEXT("const");
    Constant.Var = TEXT("out.exposed");
    Constant.Value = MakeShared<FJsonValueBoolean>(false);
    Mining::AssignDomain(TArray<FString>(), Pointers, Constant);
    TestTrue(TEXT("the support's fields are kept"), Constant.bSent && Constant.Sent == Names);

    FFlat Call = Samples[0].Vars;
    Call.Add(TEXT("out.exposed"), MakeShared<FJsonValueBoolean>(true));
    Call.Add(SentVar, SentOf(Call));
    TestTrue(TEXT("the same request shape: judged"), Holds(Constant, Call) == EHolds::No);
    Call.Add(TEXT("in.exposeToCinematics"), MakeShared<FJsonValueBoolean>(true));
    Call.Add(SentVar, SentOf(Call));
    TestTrue(TEXT("a field no supporting run sent: not judged"), Holds(Constant, Call) == EHolds::NotApplicable);

    FContract Count;
    Count.Kind = TEXT("linear");
    Count.Var = TEXT("out.count");
    Count.Other = TEXT("in.points#");
    Count.bSent = true;
    Count.Sent = Names;
    Call.Add(TEXT("out.count"), Num(0));
    TestTrue(TEXT("a relation is judged whatever was sent"), Holds(Count, Call) == EHolds::No);

    FContract RoundTrip;
    TestTrue(TEXT("the shape survives the file form"), ContractFromJson(ContractToJson(Constant), RoundTrip) && RoundTrip.bSent && RoundTrip.Sent == Names);

    // Both branches of a split, and two conditions at once: a panel fills the canvas only with no slot sent and the
    // canvas empty before, where a tree with no root yet counts as empty (its root's slots were not there to count).
    FContract Fill;
    Fill.Kind = TEXT("const");
    Fill.Var = TEXT("@in.tree.name/Slot.LayoutData.Anchors.Maximum.X");
    Fill.Value = Num(1);
    Fill.Guard = TEXT("@in.widgetPath/pre/WidgetTree.RootWidget.Slots#");
    Fill.GuardValue = Num(0);
    Fill.AndGuard = TEXT("in.tree.slot.size#");
    Fill.AndGuardValue = MakeShared<FJsonValueNull>();
    FFlat Fresh;
    Fresh.Add(TEXT("@in.tree.name/@exists"), MakeShared<FJsonValueBoolean>(true));
    Fresh.Add(TEXT("@in.tree.name/Slot.LayoutData.Anchors.Maximum.X"), Num(0));
    Fresh.Add(TEXT("@in.widgetPath/pre/WidgetTree.RootWidget"), MakeShared<FJsonValueNull>());
    TestTrue(TEXT("no root before (None): its slots count 0, and the unfilled panel breaks the claim"), Holds(Fill, Fresh) == EHolds::No);
    FFlat Slotted = Fresh;
    Slotted.Add(TEXT("in.tree.slot.size#"), Num(2));
    TestTrue(TEXT("a slot sent: the other branch, not judged"), Holds(Fill, Slotted) == EHolds::NotApplicable);
    FFlat Unread = Fresh;
    Unread.Remove(TEXT("@in.widgetPath/pre/WidgetTree.RootWidget"));
    TestTrue(TEXT("a state before never read says nothing of what was empty"), Holds(Fill, Unread) == EHolds::NotApplicable);
    FFlat Holding = Fresh;
    Holding.Add(TEXT("@in.widgetPath/pre/WidgetTree.RootWidget"), MakeShared<FJsonValueString>(TEXT("/Game/UI/W.W:WidgetTree.Root")));
    Holding.Add(TEXT("@in.widgetPath/pre/WidgetTree.RootWidget.Slots#"), Num(2));
    TestTrue(TEXT("a root that held panels before: not judged"), Holds(Fill, Holding) == EHolds::NotApplicable);
    FContract FillBack;
    TestTrue(TEXT("both conditions survive the file form"), ContractFromJson(ContractToJson(Fill), FillBack) && FillBack.AndGuard == Fill.AndGuard &&
             FillBack.AndGuardValue.IsValid() && FillBack.AndGuardValue->Type == EJson::Null);
    return true;
}
#endif
