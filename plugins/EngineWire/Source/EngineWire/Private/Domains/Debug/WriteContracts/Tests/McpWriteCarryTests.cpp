// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for relations between two objects a call names (McpWriteMineRelations.cpp, Carries): a mesh converted
// from an actor holds the actor's material, whichever material that was, and a mesh that comes out with the engine's
// grid material instead breaks it. A path shape that restates only the asset its object lives in is not kept.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
using namespace McpWriteContracts;

FStoredObject& Bound(FStoredSample& Sample, const TCHAR* Key, const FString& Path)
{
    FStoredObject& Object = Sample.Objects.AddDefaulted_GetRef();
    Object.Key = Key;
    Object.Path = Path;
    Object.PathValue = MakeShared<FJsonValueString>(Path);
    Sample.Vars.Add(FString(Key) + TEXT("/@exists"), MakeShared<FJsonValueBoolean>(true));
    return Object;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteCarryTest, "EngineWire.Debug.WriteContracts.Carry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteCarryTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TArray<FStoredSample> Samples;
    for (int32 I = 0; I < 8; ++I)
    {
        FStoredSample& Sample = Samples.AddDefaulted_GetRef();
        const FString Material = FString::Printf(TEXT("/Game/M/M_%d.M_%d"), I % 4, I % 4);
        Sample.Vars.Add(TEXT("in.actorName"), MakeShared<FJsonValueString>(FString::Printf(TEXT("Crate%d"), I)));
        Sample.Vars.Add(TEXT("in.outputPath"), MakeShared<FJsonValueString>(FString::Printf(TEXT("/Game/G/SM_%d"), I)));
        Sample.Signature = 900 + I;
        Sample.NamedSignature = Sample.Signature;
        Bound(Sample, TEXT("@in.actorName"), FString::Printf(TEXT("/Game/Map.Map:PersistentLevel.Crate%d"), I))
            .Set.Add(TEXT("Mesh.OverrideMaterials[0]"), MakeShared<FJsonValueString>(Material));
        FStoredObject& Mesh = Bound(Sample, TEXT("@in.outputPath"), FString::Printf(TEXT("/Game/G/SM_%d.SM_%d"), I, I));
        Mesh.Set.Add(TEXT("StaticMaterials[0].MaterialInterface"), MakeShared<FJsonValueString>(Material));
        Mesh.Set.Add(TEXT("Owner"), MakeShared<FJsonValueString>(FString::Printf(TEXT("/Game/G/SM_%d.SM_%d:Fixture.Card1"), I, I)));
    }
    TArray<const FStoredSample*> Pointers;
    for (const FStoredSample& Sample : Samples) Pointers.Add(&Sample);
    TArray<FContract> Mined;
    MineScope(FString(), Pointers, 0.01, Mined);
    const FContract* Carry = Mined.FindByPredicate([](const FContract& C) {
        return C.Kind == TEXT("equal") && C.Var == TEXT("@in.outputPath/StaticMaterials[0].MaterialInterface"); });
    TestTrue(TEXT("the mesh holds the actor's material"), Carry && Carry->Other == TEXT("@in.actorName/Mesh.OverrideMaterials[0]"));
    TestFalse(TEXT("a fixed neighbour name inside the asset is no shape"), Mined.ContainsByPredicate([](const FContract& C) {
        return C.Kind == TEXT("shape") && C.Var == TEXT("@in.outputPath/Owner"); }));
    TestFalse(TEXT("across two packages the mesh's material is no alias of the actor's"),
              Mining::Aliases(Pointers).Contains(TEXT("@in.outputPath/StaticMaterials[0].MaterialInterface")));
    if (Carry)
    {
        FFlat Call;
        Call.Add(TEXT("@in.outputPath/@exists"), MakeShared<FJsonValueBoolean>(true));
        Call.Add(TEXT("@in.actorName/@exists"), MakeShared<FJsonValueBoolean>(true));
        Call.Add(TEXT("@in.actorName/Mesh.OverrideMaterials[0]"), MakeShared<FJsonValueString>(TEXT("/Game/M/M_9.M_9")));
        Call.Add(TEXT("@in.outputPath/StaticMaterials[0].MaterialInterface"),
                 MakeShared<FJsonValueString>(TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial")));
        TestTrue(TEXT("a mesh that lost the material breaks it"), Holds(*Carry, Call) == EHolds::No);
    TestFalse(TEXT("the carry is a relation the call made, not the asset's own structure"), Mining::SamePackageReference(*Carry, Pointers));
    }

    // One panel slot read as @in.tree.name/Slot and as the widget's RootWidget.Slots[0]: one claim, kept on the simpler.
    TArray<FStoredSample> Widgets;
    for (int32 I = 0; I < 4; ++I)
    {
        FStoredSample& Sample = Widgets.AddDefaulted_GetRef();
        Sample.bIds = true;
        const FString Asset = FString::Printf(TEXT("/Game/UI/WBP_%d.WBP_%d"), I, I);
        const FString Slot = Asset + TEXT(":WidgetTree.CanvasPanel_0.CanvasPanelSlot_0");
        FStoredObject& Widget = Bound(Sample, TEXT("@in.widgetPath"), Asset);
        Widget.Set.Add(TEXT("WidgetTree.RootWidget.Slots[0].LayoutData.Anchors.Maximum.X"), MakeShared<FJsonValueNumber>(I * 0.25));
        Widget.Ids.Add(TEXT("WidgetTree.RootWidget.Slots[0]."), Slot);
        // Another slot of the same widget read with the same values is a different object: no claim is dropped for it.
        Widget.Set.Add(TEXT("WidgetTree.RootWidget.Slots[1].LayoutData.Anchors.Maximum.X"), MakeShared<FJsonValueNumber>(I * 0.25));
        Widget.Ids.Add(TEXT("WidgetTree.RootWidget.Slots[1]."), Asset + TEXT(":WidgetTree.CanvasPanel_0.CanvasPanelSlot_1"));
        FStoredObject& Tree = Bound(Sample, TEXT("@in.tree.name"), Asset + TEXT(":WidgetTree.Layout"));
        Tree.Set.Add(TEXT("Slot.LayoutData.Anchors.Maximum.X"), MakeShared<FJsonValueNumber>(I * 0.25));
        Tree.Ids.Add(TEXT("Slot."), Slot);
    }
    TArray<const FStoredSample*> WidgetPointers;
    for (const FStoredSample& Sample : Widgets) WidgetPointers.Add(&Sample);
    TArray<FContract> Twice;
    for (const TCHAR* Var : {TEXT("@in.widgetPath/WidgetTree.RootWidget.Slots[0].LayoutData.Anchors.Maximum.X"), TEXT("@in.tree.name/Slot.LayoutData.Anchors.Maximum.X"),
                             TEXT("@in.widgetPath/WidgetTree.RootWidget.Slots[1].LayoutData.Anchors.Maximum.X")})
    {
        FContract& C = Twice.AddDefaulted_GetRef();
        C.Kind = TEXT("equal");
        C.Var = Var;
        C.Other = TEXT("in.tree.slot.anchors[2]");
    }
    const TBitArray<> Drop = Mining::SameObjectTwice(Twice, WidgetPointers);
    TestTrue(TEXT("the longer name's claim goes, the simpler stays"), Drop[0] && !Drop[1]);
    TestFalse(TEXT("a sibling slot with equal values is another object"), Drop[2]);
    return true;
}
#endif
