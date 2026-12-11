// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the miner (McpWriteMine.h): a read-back over varied requests is kept and one broken sample drops it;
// a constant over varied requests is kept unless it is the class default; too few different requests justify nothing;
// a relation that holds only for one value of a field is kept with that guard; a count follows a request size; and the
// judge reads a contract the way the miner does (a missing object is not a violation).

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

#include "Core/Journal/McpChangeJournal.h"
#include "Components/CanvasPanel.h"
#include "Components/TextBlock.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
using namespace McpWriteContracts;

TSharedPtr<FJsonValue> N(double V) { return MakeShared<FJsonValueNumber>(V); }
TSharedPtr<FJsonValue> S(const FString& V) { return MakeShared<FJsonValueString>(V); }

// Samples whose request sends padding i (and mode a or b) and whose widget @in.name reads Slot.Padding.Left back.
TArray<FStoredSample> Widgets(int32 Count, const FFlat& Defaults, int32 BrokenAt = INDEX_NONE)
{
    TArray<FStoredSample> Out;
    for (int32 I = 0; I < Count; ++I)
    {
        FStoredSample& Sample = Out.AddDefaulted_GetRef();
        Sample.Vars.Add(TEXT("in.name"), S(FString::Printf(TEXT("W%d"), I)));
        Sample.Vars.Add(TEXT("in.padding"), N(I + 1));
        Sample.Vars.Add(TEXT("in.mode"), S(I % 2 ? TEXT("b") : TEXT("a")));
        Sample.Vars.Add(TEXT("in.points#"), N(I % 5 + 1));
        Sample.Vars.Add(TEXT("@in.name/@exists"), MakeShared<FJsonValueBoolean>(true));
        Sample.Vars.Add(TEXT("@touch/added#"), N(I % 5 + 1));
        Sample.Signature = 1000 + I;
        Sample.NamedSignature = Sample.Signature;
        // Three runs (fixtures) take turns: a constant on an object's state needs two of them (Constants), and these
        // claims are about the write, not one fixture.
        Sample.Run = FString::Printf(TEXT("run%d"), I % 3);
        FStoredObject& Object = Sample.Objects.AddDefaulted_GetRef();
        Object.Key = TEXT("@in.name");
        Object.Path = FString::Printf(TEXT("/Game/UI/W%d"), I);
        Object.Defaults = &Defaults;
        Object.Set.Add(TEXT("Slot.Padding.Left"), N(I == BrokenAt ? 0 : I + 1));
        Object.Set.Add(TEXT("Collision"), S(TEXT("Complex")));
        Object.Set.Add(TEXT("Tint"), S(I % 2 ? TEXT("Grey") : TEXT("White")));
    }
    return Out;
}

TArray<const FStoredSample*> Pointers(const TArray<FStoredSample>& Samples)
{
    TArray<const FStoredSample*> Out;
    for (const FStoredSample& Sample : Samples) Out.Add(&Sample);
    return Out;
}

const FContract* FindContract(const TArray<FContract>& All, const TCHAR* Kind, const TCHAR* Var, const TCHAR* Other = nullptr)
{
    return All.FindByPredicate([&](const FContract& C) { return C.Kind == Kind && C.Var == Var && (!Other || C.Other == Other); });
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteMineTest, "EngineWire.Debug.WriteContracts.Mine",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteMineTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    FFlat Defaults;
    Defaults.Add(TEXT("Slot.Padding.Left"), N(0));
    Defaults.Add(TEXT("Collision"), S(TEXT("Default")));
    {
        const TArray<FStoredSample> Samples = Widgets(10, Defaults);
        TArray<FContract> Mined;
        MineScope(FString(), Pointers(Samples), 0.01, Mined);
        const FContract* ReadBack = FindContract(Mined, TEXT("equal"), TEXT("@in.name/Slot.Padding.Left"), TEXT("in.padding"));
        TestNotNull(TEXT("the padding sent reads back on the widget it names"), ReadBack);
        TestTrue(TEXT("ten distinct paddings cannot match by chance"), ReadBack && ReadBack->Chance < 1e-6 && ReadBack->Samples == 10);
        TestNotNull(TEXT("a collision no call left at its default is a constant"), FindContract(Mined, TEXT("const"), TEXT("@in.name/Collision")));
        TestNotNull(TEXT("the object the name binds is always there"), FindContract(Mined, TEXT("const"), TEXT("@in.name/@exists")));
        TestNull(TEXT("a tint that varies is no constant"), FindContract(Mined, TEXT("const"), TEXT("@in.name/Tint")));
        const FContract* Added = FindContract(Mined, TEXT("linear"), TEXT("@touch/added#"), TEXT("in.points#"));
        TestTrue(TEXT("the actors added follow the points sent, one each"), Added && FMath::IsNearlyEqual(Added->A, 1.0) && FMath::IsNearlyZero(Added->B));
    }
    {
        const TArray<FStoredSample> Samples = Widgets(10, Defaults, 4);
        TArray<FContract> Mined;
        MineScope(FString(), Pointers(Samples), 0.01, Mined);
        TestNull(TEXT("one sample that dropped the padding falsifies the read-back"),
                 FindContract(Mined, TEXT("equal"), TEXT("@in.name/Slot.Padding.Left"), TEXT("in.padding")));
    }
    {
        FFlat ComplexDefault = Defaults;
        ComplexDefault.Add(TEXT("Collision"), S(TEXT("Complex")));
        const TArray<FStoredSample> Samples = Widgets(10, ComplexDefault);
        TArray<FContract> Mined;
        MineScope(FString(), Pointers(Samples), 0.01, Mined);
        TestNull(TEXT("a value the class default already holds says nothing about the call"), FindContract(Mined, TEXT("const"), TEXT("@in.name/Collision")));
    }
    {
        const TArray<FStoredSample> Samples = Widgets(3, Defaults);
        TArray<FContract> Mined;
        MineScope(FString(), Pointers(Samples), 0.01, Mined);
        TestNull(TEXT("three different requests do not justify a constant"), FindContract(Mined, TEXT("const"), TEXT("@in.name/Collision")));
    }
    {
        // Tint is White whenever mode is a: a guarded constant once the samples are split on mode.
        TArray<FStoredSample> Samples = Widgets(20, Defaults);
        TArray<const FStoredSample*> ModeA;
        for (const FStoredSample& Sample : Samples) if ((*Sample.Get(TEXT("in.mode")))->AsString() == TEXT("a")) ModeA.Add(&Sample);
        TArray<FContract> Mined;
        MineScope(FString(), ModeA, 0.01, Mined);
        const FContract* White = FindContract(Mined, TEXT("const"), TEXT("@in.name/Tint"));
        TestTrue(TEXT("within mode a the tint is White"), White && White->Value.IsValid() && White->Value->AsString() == TEXT("White"));
    }
    {
        // The same object written ten times is one observation of its collision; a count every call found already
        // there is the object's, not the call's.
        TArray<FStoredSample> Samples = Widgets(10, Defaults);
        for (FStoredSample& Sample : Samples)
        {
            Sample.Objects[0].Path = TEXT("/Game/UI/W0");
            Sample.Objects[0].Set.Add(TEXT("Rows#"), N(3));
            Sample.Objects[0].Pre.Add(TEXT("Rows#"), N(3));
            Sample.Objects[0].bHasPre = true;
        }
        TArray<FContract> Mined;
        MineScope(FString(), Pointers(Samples), 0.01, Mined);
        TestNull(TEXT("one object written over and over justifies no constant"), FindContract(Mined, TEXT("const"), TEXT("@in.name/Collision")));
        TestNull(TEXT("a count no call moved is a frame condition"), FindContract(Mined, TEXT("const"), TEXT("@in.name/Rows#")));
        const TArray<FString> Fields = Mining::Categorical(Pointers(Samples));
        TestTrue(TEXT("a mode sent over and over is a choice; a fresh name each call is not"), Fields.Contains(TEXT("in.mode")) && !Fields.Contains(TEXT("in.name")));
        for (int32 I = 0; I < Samples.Num(); ++I)
        {
            Samples[I].Vars.Add(TEXT("in.color[3]"), N(I % 2 ? 1 : 0.85));
            Samples[I].Vars.Add(TEXT("in.children#"), N(1 + I % 2));
            Samples[I].Vars.Add(TEXT("in.level"), N(I % 2));
        }
        const TArray<FString> Amounts = Mining::Categorical(Pointers(Samples));
        TestTrue(TEXT("a colour's alpha and a list's size are amounts, a whole number sent on its own a choice"),
                 !Amounts.Contains(TEXT("in.color[3]")) && !Amounts.Contains(TEXT("in.children#")) && Amounts.Contains(TEXT("in.level")));
    }
    {
        // Where a call puts what it makes: a state graph under its machine node, whatever the names and indices.
        TArray<TPair<FString, FString>> Parts;
        ShapeParts(TEXT("root.in.blueprintPath"), S(TEXT("/Game/A/ABP_X")), Parts);
        ShapeParts(TEXT("root.in.machineName"), S(TEXT("Move")), Parts);
        ShapeParts(TEXT("in.name"), S(TEXT("Stand")), Parts);
        TSet<FString> Used;
        const FString Shape = ShapeOf(TEXT("/Game/A/ABP_X.ABP_X:AnimGraph.StateMachine_12.Move.State_0.Stand"), Parts, &Used);
        TestEqual(TEXT("a path reads as its request values, the rest kept, digits as #"), Shape,
                  FString(TEXT("{root.in.blueprintPath}.{root.in.blueprintPath~}:AnimGraph.StateMachine_#.{root.in.machineName}.State_#.{in.name}")));
        TestEqual(TEXT("three request values make it"), Used.Num(), 3);
        FContract Where;
        Where.Kind = TEXT("shape");
        Where.Var = TEXT("@in.name/@path");
        Where.Value = S(Shape);
        Where.Alternatives = Used.Array();
        FFlat Vars;
        Vars.Add(TEXT("root.in.blueprintPath"), S(TEXT("/Game/B/ABP_Y")));
        Vars.Add(TEXT("root.in.machineName"), S(TEXT("Jump")));
        Vars.Add(TEXT("in.name"), S(TEXT("Air")));
        Vars.Add(TEXT("@in.name/@exists"), MakeShared<FJsonValueBoolean>(true));
        Vars.Add(TEXT("@in.name/@path"), S(TEXT("/Game/B/ABP_Y.ABP_Y:AnimGraph.StateMachine_3.Jump.State_2.Air")));
        TestTrue(TEXT("other names, same place: holds"), Holds(Where, Vars) == EHolds::Yes);
        Vars.Add(TEXT("@in.name/@path"), S(TEXT("/Game/B/ABP_Y.ABP_Y:Jump.State_2.Air")));
        TestTrue(TEXT("the graph made under the asset instead of its node: broken"), Holds(Where, Vars) == EHolds::No);
        FContract RoundTrip;
        TestTrue(TEXT("a shape survives the file form"), ContractFromJson(ContractToJson(Where), RoundTrip) && Holds(RoundTrip, Vars) == EHolds::No);
    }
    {
        FContract Contract;
        Contract.Kind = TEXT("const");
        Contract.Var = TEXT("@touch/added#");
        Contract.Value = N(1);
        Contract.Domain.Emplace(TEXT("in.mode"), TArray<TSharedPtr<FJsonValue>>({S(TEXT("a"))}));
        FFlat Vars;
        Vars.Add(TEXT("@touch/added#"), N(2));
        Vars.Add(TEXT("in.mode"), S(TEXT("b")));
        TestTrue(TEXT("a choice the runs never made is not judged"), Holds(Contract, Vars) == EHolds::NotApplicable);
        Vars.Add(TEXT("in.mode"), S(TEXT("a")));
        TestTrue(TEXT("within the observed choices it is judged"), Holds(Contract, Vars) == EHolds::No);
        FContract RoundTrip;
        TestTrue(TEXT("the domain survives the file form"), ContractFromJson(ContractToJson(Contract), RoundTrip) && RoundTrip.Domain.Num() == 1 &&
                 Holds(RoundTrip, Vars) == EHolds::No);
        FContract Set;
        Set.Kind = TEXT("equal");
        Set.Var = TEXT("@in.name/Scale.Z");
        Set.Other = TEXT("in.scale[1]");
        Set.Alternatives.Add(TEXT("in.scale[2]"));
        FFlat Scaled;
        Scaled.Add(TEXT("in.scale[1]"), N(1));
        Scaled.Add(TEXT("in.scale[2]"), N(2));
        Scaled.Add(TEXT("@in.name/@exists"), MakeShared<FJsonValueBoolean>(true));
        Scaled.Add(TEXT("@in.name/Scale.Z"), N(2));
        TestTrue(TEXT("any member of the equality set read back holds"), Holds(Set, Scaled) == EHolds::Yes);
        Scaled.Add(TEXT("@in.name/Scale.Z"), N(3));
        TestTrue(TEXT("none of them read back is broken"), Holds(Set, Scaled) == EHolds::No);
    }
    {
        FContract Contract;
        Contract.Kind = TEXT("equal");
        Contract.Var = TEXT("@in.name/Slot.Padding.Left");
        Contract.Other = TEXT("in.padding");
        FFlat Vars;
        Vars.Add(TEXT("in.padding"), N(8));
        Vars.Add(TEXT("@in.name/@exists"), MakeShared<FJsonValueBoolean>(false));
        TestTrue(TEXT("no object there: nothing to judge"), Holds(Contract, Vars) == EHolds::NotApplicable);
        Vars.Add(TEXT("@in.name/@exists"), MakeShared<FJsonValueBoolean>(true));
        Vars.Add(TEXT("@in.name/Slot.Padding.Left"), N(0));
        TSharedPtr<FJsonValue> Actual;
        TestTrue(TEXT("padding 8 sent, 0 read back: broken"), Holds(Contract, Vars, &Actual) == EHolds::No && Actual.IsValid() && Actual->AsNumber() == 0);
        Vars.Add(TEXT("@in.name/Slot.Padding.Left"), N(8.00001));
        TestTrue(TEXT("read back within tolerance: holds"), Holds(Contract, Vars) == EHolds::Yes);
        FContract RoundTrip;
        TestTrue(TEXT("a contract survives its file form"), ContractFromJson(ContractToJson(Contract), RoundTrip) && RoundTrip.Var == Contract.Var && RoundTrip.Other == Contract.Other);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteScopesTest, "EngineWire.Debug.WriteContracts.Scopes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteScopesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TSharedPtr<FJsonObject> Payload;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT(
        "{\"widgetPath\":\"/Game/UI/WBP_Hub\",\"tree\":{\"type\":\"CanvasPanel\",\"children\":[{\"name\":\"Row\",\"padding\":[4,2],\"children\":[{\"name\":\"Play\",\"padding\":8}]}]}}")), Payload);
    TArray<FScope> Scopes;
    CollectScopes(Payload, Scopes);
    TestEqual(TEXT("the request and each child, nested children one program point"), Scopes.Num(), 3);
    TestTrue(TEXT("the root scope has the request's fields"), Scopes.Num() > 0 && Scopes[0].Path.IsEmpty() && Scopes[0].In.Contains(TEXT("in.widgetPath")));
    TestTrue(TEXT("a child and a grandchild share tree.children[]"), Scopes.Num() == 3 && Scopes[1].Path == TEXT("tree.children[]") && Scopes[2].Path == TEXT("tree.children[]"));
    TestTrue(TEXT("a list of numbers is item by item"), Scopes.Num() > 1 && Scopes[1].In.Contains(TEXT("in.padding[1]")) && Scopes[1].In.Contains(TEXT("in.padding#")));
    TestTrue(TEXT("names and paths could name objects; numbers and sentences could not"),
             CouldName(TEXT("/Game/UI/WBP_Hub")) && CouldName(TEXT("Play Button")) && !CouldName(TEXT("12")) && !CouldName(TEXT("a sentence of five words here")));
    {
        // A row the reply names only inside a sentence is named; a text ending in '/' ends the scan.
        TArray<McpChangeJournal::FRequestTouch> Touches;
        McpChangeJournal::FRequestTouch& Touch = Touches.AddDefaulted_GetRef();
        Touch.Path = TEXT("/Game/A/MI_B");
        Touch.bModified = true;
        TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
        Reply->SetStringField(TEXT("broken"), TEXT("/Game/A/M_A (its references in /Game/A/MI_B are now None)"));
        Reply->SetStringField(TEXT("mount"), TEXT("/DlcPack1/"));
        FScopeRead Root;
        AddTouchCounts(Touches, MakeShared<FJsonObject>(), Reply, Root);
        const TSharedPtr<FJsonValue>* Unnamed = Root.Vars.Find(TEXT("@frame/unnamed#"));
        TestTrue(TEXT("a path inside a reply sentence names the row it changed"), Unnamed && (*Unnamed)->AsNumber() == 0);
    }
    FFlat Flat;
    FlattenObject(GetMutableDefault<UObject>(), Flat);
    TestTrue(TEXT("an object reads its class"), Flat.Contains(TEXT("@class")));
    {
        // A widget reads its own slot, not the panel that holds the slot (nor that panel's other slots).
        UCanvasPanel* Panel = NewObject<UCanvasPanel>(GetTransientPackage());
        UTextBlock* Text = NewObject<UTextBlock>(Panel);
        UTextBlock* Sibling = NewObject<UTextBlock>(Panel);
        Panel->AddChild(Sibling);
        Panel->AddChild(Text);
        FFlat Widget;
        FlattenObject(Text, Widget);
        const TSharedPtr<FJsonValue>* Parent = Widget.Find(TEXT("Slot.Parent"));
        TestTrue(TEXT("the slot is read"), Widget.Contains(TEXT("Slot.LayoutData.Offsets.Left")));
        TestTrue(TEXT("the panel holding it is named, not read"), Parent && (*Parent)->Type == EJson::String && !Widget.Contains(TEXT("Slot.Parent.@class")));
    }
    return true;
}
#endif
