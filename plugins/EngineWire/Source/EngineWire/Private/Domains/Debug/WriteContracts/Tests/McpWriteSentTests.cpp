// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the request shape a constant was observed on (FContract::Sent): the support's top-level fields are
// kept, a call that sends one more field is not judged by the constant, the same call without it is, and a relation is
// judged whatever was sent.

#include "Domains/Debug/WriteContracts/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"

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
    return true;
}
#endif
