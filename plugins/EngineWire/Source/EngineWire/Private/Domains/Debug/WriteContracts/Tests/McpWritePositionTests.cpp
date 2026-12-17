// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for claims about a list element read by position (McpWriteMineCandidates.cpp, FixedPositions): over
// calls whose list held different numbers, Nodes[1] is a different element each time and no constant is kept for it;
// over lists of one length it is. A reply's own constant is not kept at all, nor a transient property's value, nor a
// value an object reached through a reference holds at its own class's default. A second path to one object is an alias.
// A full list is shared among a capability's scopes in turn. A constant whose exceptions split on the state the call met
// and then on request fields keeps both conditions. A claim splits on the editor's settings the call met.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
using namespace McpWriteContracts;

TArray<FStoredSample> Graphs(bool bSameLength, int32 Count = 10)
{
    TArray<FStoredSample> Out;
    for (int32 I = 0; I < Count; ++I)
    {
        FStoredSample& Sample = Out.AddDefaulted_GetRef();
        Sample.Vars.Add(TEXT("in.blueprintPath"), MakeShared<FJsonValueString>(FString::Printf(TEXT("/Game/BP_%d"), I)));
        Sample.Vars.Add(TEXT("@in.blueprintPath/@exists"), MakeShared<FJsonValueBoolean>(true));
        Sample.Vars.Add(TEXT("out.warningCount"), MakeShared<FJsonValueNumber>(0));
        Sample.Signature = 700 + I;
        Sample.NamedSignature = Sample.Signature;
        // Three runs (fixtures) take turns, uncorrelated with the splits below: a constant on an object's state needs
        // two of them (Constants).
        Sample.Run = FString::Printf(TEXT("run%d"), I % 3);
        FStoredObject& Object = Sample.Objects.AddDefaulted_GetRef();
        Object.Key = TEXT("@in.blueprintPath");
        Object.Path = FString::Printf(TEXT("/Game/BP_%d.BP_%d"), I, I);
        Object.Set.Add(TEXT("Nodes#"), MakeShared<FJsonValueNumber>(bSameLength ? 3 : 2 + I % 3));
        Object.Set.Add(TEXT("Nodes[1].EnabledState"), MakeShared<FJsonValueString>(TEXT("Enabled")));
        Object.Set.Add(TEXT("Mode"), MakeShared<FJsonValueString>(TEXT("Complex")));
        Sample.Vars.Add(TEXT("in.nodeName"), MakeShared<FJsonValueString>(FString::Printf(TEXT("Step%d"), I)));
        Object.Set.Add(TEXT("Nodes[1].Graph"), MakeShared<FJsonValueString>(FString::Printf(TEXT("/Game/BP_%d.BP_%d:EventGraph.Step%d"), I, I, I)));
    }
    return Out;
}

bool HasConst(const TArray<FContract>& All, const TCHAR* Var)
{
    return All.ContainsByPredicate([Var](const FContract& C) { return C.Kind == TEXT("const") && C.Var == Var; });
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWritePositionTest, "EngineWire.Debug.WriteContracts.Positions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWritePositionTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    for (const bool bSameLength : {false, true})
    {
        const TArray<FStoredSample> Samples = Graphs(bSameLength);
        TArray<const FStoredSample*> Pointers;
        for (const FStoredSample& Sample : Samples) Pointers.Add(&Sample);
        TArray<FContract> Mined;
        MineScope(FString(), Pointers, 0.01, Mined);
        TestTrue(TEXT("a value with no position is kept either way"), HasConst(Mined, TEXT("@in.blueprintPath/Mode")));
        TestFalse(TEXT("a reply's own constant is no write postcondition"), HasConst(Mined, TEXT("out.warningCount")));
        TestEqual(bSameLength ? TEXT("lists of one length: the element at [1] is kept") : TEXT("lists of other lengths: the element at [1] is not"),
                  HasConst(Mined, TEXT("@in.blueprintPath/Nodes[1].EnabledState")), bSameLength);
        TestEqual(TEXT("and so is its path's shape"), Mined.ContainsByPredicate([](const FContract& C) {
            return C.Kind == TEXT("shape") && C.Var == TEXT("@in.blueprintPath/Nodes[1].Graph"); }), bSameLength);
    }
    {
        // A hover tint that only calls sending a colour set: kept, guarded by the field the one exception left out.
        TArray<FStoredSample> Buttons = Graphs(true);
        for (int32 I = 0; I < Buttons.Num(); ++I)
        {
            if (I > 0) Buttons[I].Vars.Add(TEXT("in.color#"), MakeShared<FJsonValueNumber>(4));
            Buttons[I].Objects[0].Set.Add(TEXT("Hovered.Tint"), MakeShared<FJsonValueNumber>(I > 0 ? 1.25 : 0.72));
        }
        TArray<const FStoredSample*> Pointers;
        for (const FStoredSample& Sample : Buttons) Pointers.Add(&Sample);
        TArray<FContract> Mined;
        MineScope(FString(), Pointers, 0.01, Mined);
        const FContract* Tint = Mined.FindByPredicate([](const FContract& C) { return C.Kind == TEXT("const") && C.Var == TEXT("@in.blueprintPath/Hovered.Tint"); });
        TestTrue(TEXT("the tint is kept when a colour is sent"), Tint && Tint->Guard == TEXT("in.color#"));
    }
    {
        // A full list is shared among the scopes in turn: twenty claims about each child do not crowd out the request's.
        TArray<FStoredSample> Root = Graphs(true);
        TArray<FStoredSample> Children = Graphs(true);
        for (FStoredSample& Child : Children)
        {
            for (int32 K = 0; K < 20; ++K) Child.Objects[0].Set.Add(FString::Printf(TEXT("Child%d"), K), MakeShared<FJsonValueString>(TEXT("Same")));
        }
        Mining::FScopes Scopes;
        Scopes.Add(FString(), Root);
        Scopes.Add(TEXT("children[]"), Children);
        FMineOptions Options;
        Options.MaxPerCapability = 6;
        TArray<FContract> Mined;
        MineCapability(Scopes, Options, Mined);
        TestEqual(TEXT("the list is full"), Mined.Num(), 6);
        TestEqual(TEXT("the request keeps its share"), Mined.FilterByPredicate([](const FContract& C) { return C.Scope.IsEmpty(); }).Num(), 3);
    }
    {
        // A panel fills the canvas only when the canvas held nothing before and no slot or parent slot was given: one
        // level deeper than a single split, the state the call met first, then the request fields of the rest.
        TArray<FStoredSample> Panels = Graphs(true, 20);
        for (int32 I = 0; I < Panels.Num(); ++I)
        {
            const bool bHeld = I >= 4 && I < 17; // 0-3 met a canvas with children; 17-19 sent a slot or a parent slot
            if (I == 17 || I == 18) Panels[I].Vars.Add(TEXT("in.slot.size#"), MakeShared<FJsonValueNumber>(2));
            if (I == 19) Panels[I].Vars.Add(TEXT("in.parentSlot"), MakeShared<FJsonValueString>(TEXT("Row")));
            // a slot given in full brings more fields than the cover picks: the parent slot is still found
            if (I == 17) for (const TCHAR* Field : {TEXT("in.slot.position#"), TEXT("in.slot.anchors#"), TEXT("in.slot.alignment#")}) Panels[I].Vars.Add(Field, MakeShared<FJsonValueNumber>(2));
            if (I == 5) Panels[I].Vars.Add(TEXT("in.slot.zOrder"), MakeShared<FJsonValueNumber>(1));
            Panels[I].Objects[0].bHasPre = true;
            Panels[I].Objects[0].Pre.Add(TEXT("Children#"), MakeShared<FJsonValueNumber>(I < 4 ? 2 : 0));
            Panels[I].Objects[0].Set.Add(TEXT("Fill"), MakeShared<FJsonValueNumber>(bHeld ? 1 : 0));
        }
        TArray<const FStoredSample*> Pointers;
        for (const FStoredSample& Sample : Panels) Pointers.Add(&Sample);
        TArray<FContract> Mined;
        MineScope(FString(), Pointers, 0.01, Mined);
        const FContract* Fill = Mined.FindByPredicate([](const FContract& C) { return C.Kind == TEXT("const") && C.Var == TEXT("@in.blueprintPath/Fill"); });
        TestTrue(TEXT("the fill holds where the canvas was empty"), Fill && Fill->Guard == TEXT("@in.blueprintPath/pre/Children#"));
        const TArray<FString> Request = Fill ? GuardNames(Fill->AndGuard) : TArray<FString>();
        TestTrue(TEXT("and no slot or parent slot was sent"), Request.Contains(TEXT("in.parentSlot")) && Request.Contains(TEXT("in.slot.size#")));
        TestFalse(TEXT("a slot field a filling call sent is not one of them"), Request.Contains(TEXT("in.slot.zOrder")));
    }
    {
        // A light is made movable where dynamic global illumination is on, as the editor's settings had it when the call
        // ran: a setting is a condition of a claim, never a claim, and a call recorded before settings were read says
        // nothing of them (some of those met Lumen too).
        TArray<FStoredSample> Rigs = Graphs(true, 40);
        for (int32 I = 0; I < Rigs.Num(); ++I)
        {
            const bool bRead = I >= 6, bLumen = bRead ? I % 2 == 0 : I < 2;
            if (bRead)
            {
                Rigs[I].Vars.Add(EnvRead, MakeShared<FJsonValueNumber>(bLumen ? 2 : 1));
                Rigs[I].Vars.Add(TEXT("@env/r.Editor.Theme"), MakeShared<FJsonValueString>(TEXT("Dark")));
                if (bLumen) Rigs[I].Vars.Add(TEXT("@env/r.DynamicGlobalIlluminationMethod"), MakeShared<FJsonValueString>(TEXT("1")));
            }
            // a mobility asked for (static) is what the light gets, Lumen or not: a few such calls lie outside the claim
            const bool bStatic = I == 6 || I == 10 || I == 14;
            if (bStatic) Rigs[I].Vars.Add(TEXT("in.lightMobility"), MakeShared<FJsonValueString>(TEXT("static")));
            Rigs[I].Objects[0].Set.Add(TEXT("Mobility"), MakeShared<FJsonValueString>(bStatic ? TEXT("Static") : bLumen ? TEXT("Movable") : TEXT("Stationary")));
        }
        Mining::FScopes Scopes;
        Scopes.Add(FString(), Rigs);
        FMineOptions Options;
        TArray<FContract> Mined;
        MineCapability(Scopes, Options, Mined);
        const FContract* Movable = Mined.FindByPredicate([](const FContract& C) { return C.Kind == TEXT("const") && C.Var == TEXT("@in.blueprintPath/Mobility") && C.Value.IsValid() && C.Value->AsString() == TEXT("Movable"); });
        TestTrue(TEXT("the light is movable where the call met dynamic global illumination"), Movable && Movable->Guard == TEXT("@env/r.DynamicGlobalIlluminationMethod"));
        const TPair<FString, TArray<TSharedPtr<FJsonValue>>>* Field = Movable ? Movable->Domain.FindByPredicate([](const auto& P) { return P.Key == TEXT("in.lightMobility"); }) : nullptr;
        TestTrue(TEXT("and where no mobility was asked for: one asked for lies outside its domain"), Field &&
                 !Field->Value.ContainsByPredicate([](const TSharedPtr<FJsonValue>& V) { return V.IsValid() && V->Type == EJson::String && V->AsString() == TEXT("static"); }));
        TestFalse(TEXT("a setting is no claim"), Mined.ContainsByPredicate([](const FContract& C) { return C.Var.StartsWith(EnvPrefix) || C.Other.StartsWith(EnvPrefix); }));
        TestFalse(TEXT("a setting every call that read settings met the same way splits nothing"), Mined.ContainsByPredicate([](const FContract& C) { return C.Guard == TEXT("@env/r.Editor.Theme"); }));
    }
    {
        // As many mobilities asked for as a quarter of the calls that asked for none: still calls outside the claim's
        // domain, not a split of it (the claim stands where no mobility is asked for).
        TArray<FStoredSample> Rigs = Graphs(true, 40);
        for (int32 I = 0; I < Rigs.Num(); ++I)
        {
            const bool bLumen = I % 2 == 0;
            Rigs[I].Vars.Add(EnvRead, MakeShared<FJsonValueNumber>(bLumen ? 2 : 1));
            if (bLumen) Rigs[I].Vars.Add(TEXT("@env/r.DynamicGlobalIlluminationMethod"), MakeShared<FJsonValueString>(TEXT("1")));
            const bool bAsked = I % 8 == 0 || I % 8 == 2;
            if (bAsked) Rigs[I].Vars.Add(TEXT("in.lightMobility"), MakeShared<FJsonValueString>(I % 16 < 8 ? TEXT("static") : TEXT("stationary")));
            Rigs[I].Objects[0].Set.Add(TEXT("Mobility"), MakeShared<FJsonValueString>(bAsked ? (I % 16 < 8 ? TEXT("Static") : TEXT("Stationary")) : bLumen ? TEXT("Movable") : TEXT("Stationary")));
        }
        Mining::FScopes Scopes;
        Scopes.Add(FString(), Rigs);
        FMineOptions Options;
        TArray<FContract> Mined;
        MineCapability(Scopes, Options, Mined);
        const FContract* Movable = Mined.FindByPredicate([](const FContract& C) { return C.Kind == TEXT("const") && C.Var == TEXT("@in.blueprintPath/Mobility") && C.Value.IsValid() && C.Value->AsString() == TEXT("Movable"); });
        TestTrue(TEXT("many mobilities asked for lie outside the movable claim, which stands"), Movable && Movable->Guard == TEXT("@env/r.DynamicGlobalIlluminationMethod"));
    }
    {
        // A parent panel the walk reached through a widget's slot: its opacity 1 is the panel class's own default, so no
        // call established it; its 0.5 visibility opacity is not.
        TArray<FStoredSample> Children = Graphs(true);
        for (FStoredSample& Sample : Children)
        {
            Sample.Objects[0].Set.Add(TEXT("Slot.Parent.@class"), MakeShared<FJsonValueString>(TEXT("CanvasPanel")));
            Sample.Objects[0].Set.Add(TEXT("Slot.Parent.RenderOpacity"), MakeShared<FJsonValueNumber>(1));
            Sample.Objects[0].Set.Add(TEXT("Slot.Parent.bIsEnabled"), MakeShared<FJsonValueBoolean>(false));
        }
        TArray<const FStoredSample*> Pointers;
        for (const FStoredSample& Sample : Children) Pointers.Add(&Sample);
        TArray<FContract> Mined;
        MineScope(FString(), Pointers, 0.01, Mined);
        TestFalse(TEXT("a parent's value at its own class default is not the call's"), HasConst(Mined, TEXT("@in.blueprintPath/Slot.Parent.RenderOpacity")));
        TestTrue(TEXT("a parent's value away from it is kept"), HasConst(Mined, TEXT("@in.blueprintPath/Slot.Parent.bIsEnabled")));
    }
    {
        // A widget's Slot.Content is the widget again, and its parent's Slots[1].Parent is the parent: aliases. Its
        // material, a reference two different calls set, is not anyone's alias.
        TArray<FStoredSample> Widgets = Graphs(true);
        for (int32 I = 0; I < Widgets.Num(); ++I)
        {
            FStoredObject& Object = Widgets[I].Objects[0];
            Object.Set.Add(TEXT("Slot.Content"), MakeShared<FJsonValueString>(Object.Path));
            Object.Set.Add(TEXT("Slot.Parent.Slot.Content"), MakeShared<FJsonValueString>(Object.Path + TEXT(":Panel")));
            Object.Set.Add(TEXT("Slot.Parent.Slots[1].Parent"), MakeShared<FJsonValueString>(Object.Path + TEXT(":Panel")));
            Object.Set.Add(TEXT("Material"), MakeShared<FJsonValueString>(I % 2 ? TEXT("/Game/M_A.M_A") : TEXT("/Game/M_B.M_B")));
        }
        TArray<const FStoredSample*> Pointers;
        for (const FStoredSample& Sample : Widgets) Pointers.Add(&Sample);
        const TSet<FString> Aliases = Mining::Aliases(Pointers);
        TestTrue(TEXT("Slot.Content is the widget's own path"), Aliases.Contains(TEXT("@in.blueprintPath/Slot.Content")));
        TestTrue(TEXT("the longer path to the parent goes"), Aliases.Contains(TEXT("@in.blueprintPath/Slot.Parent.Slots[1].Parent")));
        TestFalse(TEXT("the simpler path to the parent stays"), Aliases.Contains(TEXT("@in.blueprintPath/Slot.Parent.Slot.Content")));
        TestFalse(TEXT("the widget's own path stays"), Aliases.Contains(TEXT("@in.blueprintPath/@path")));
        TestFalse(TEXT("a material is no alias"), Aliases.Contains(TEXT("@in.blueprintPath/Material")));
    }
    {
        // Traces that keep every value before: a mode every call found already set is the object's (a frame), not the
        // write's; on calls that made the object it is the write's.
        for (const bool bExisted : {true, false})
        {
            TArray<FStoredSample> Edits = Graphs(true);
            for (FStoredSample& Sample : Edits)
            {
                FStoredObject& Object = Sample.Objects[0];
                Object.bPreAll = true;
                Object.bHasPre = bExisted;
                if (bExisted) Object.Pre.Add(TEXT("Mode"), MakeShared<FJsonValueString>(TEXT("Complex")));
            }
            TArray<const FStoredSample*> Pointers;
            for (const FStoredSample& Sample : Edits) Pointers.Add(&Sample);
            TArray<FContract> Mined;
            MineScope(FString(), Pointers, 0.01, Mined);
            TestEqual(bExisted ? TEXT("a mode found already set is a frame") : TEXT("a mode set on a new object is the write's"),
                      HasConst(Mined, TEXT("@in.blueprintPath/Mode")), !bExisted);
        }
    }
    // A transient property is the editor's state, never a write's: a Blueprint's compile status is left out, what a
    // call writes into a mesh's collision is kept.
    TestTrue(TEXT("a Blueprint's Status is transient"), Mining::IsTransientState(TEXT("/Script/Engine.Blueprint#1"), TEXT("Status")));
    TestTrue(TEXT("an actor's GUID is an identity, not a write"), Mining::IsTransientState(TEXT("/Script/Engine.StaticMeshActor#1"), TEXT("ActorGuid.A")));
    TestFalse(TEXT("its parent class is not"), Mining::IsTransientState(TEXT("/Script/Engine.Blueprint#1"), TEXT("ParentClass")));
    TestTrue(TEXT("by the archetype a trace keys an object by"), Mining::IsTransientState(TEXT("/Script/Engine.Default__Blueprint#1"), TEXT("Status")));
    TestFalse(TEXT("whose other values are not"), Mining::IsTransientState(TEXT("/Script/Engine.Default__Blueprint#1"), TEXT("ParentClass")));
    TestFalse(TEXT("collision under an instanced body setup is not"), Mining::IsTransientState(
        TEXT("/Script/GeometryFramework.DynamicMeshActor#1"), TEXT("DynamicMeshComponent.MeshBodySetup.CollisionTraceFlag")));
    {
        // A GUID is found under the runtime class of each object on the path (a material's EditorOnlyData is declared
        // as the interface's); the colour the expression holds is kept.
        FFlat Material;
        Material.Add(TEXT("EditorOnlyData.@class"), MakeShared<FJsonValueString>(TEXT("MaterialEditorOnlyData")));
        Material.Add(TEXT("EditorOnlyData.EmissiveColor.Expression.@class"), MakeShared<FJsonValueString>(TEXT("MaterialExpressionConstant3Vector")));
        Material.Add(TEXT("EditorOnlyData.EmissiveColor.Expression.MaterialExpressionGuid.A"), MakeShared<FJsonValueNumber>(27402732));
        Material.Add(TEXT("EditorOnlyData.EmissiveColor.Expression.Constant.R"), MakeShared<FJsonValueNumber>(0.5));
        Mining::DropTransient(TEXT("/Script/Engine.Material#1"), Material);
        TestFalse(TEXT("the expression's GUID is left out"), Material.Contains(TEXT("EditorOnlyData.EmissiveColor.Expression.MaterialExpressionGuid.A")));
        TestTrue(TEXT("its colour is kept"), Material.Contains(TEXT("EditorOnlyData.EmissiveColor.Expression.Constant.R")));
    }
    {
        // A deleted Blueprint's default object keeps the layout of the class it derives from: its actor GUID goes.
        FFlat Blueprint;
        Blueprint.Add(TEXT("ParentClass"), MakeShared<FJsonValueString>(TEXT("/Script/Engine.Actor")));
        Blueprint.Add(TEXT("CDO.@class"), MakeShared<FJsonValueString>(TEXT("BP_WCRGoneForGood_C")));
        Blueprint.Add(TEXT("CDO.ActorGuid.A"), MakeShared<FJsonValueNumber>(12345));
        Blueprint.Add(TEXT("CDO.bHidden"), MakeShared<FJsonValueBoolean>(true));
        Mining::DropTransient(TEXT("/Script/Engine.Blueprint#1"), Blueprint);
        TestFalse(TEXT("its default object's GUID is left out"), Blueprint.Contains(TEXT("CDO.ActorGuid.A")));
        TestTrue(TEXT("what it sets is kept"), Blueprint.Contains(TEXT("CDO.bHidden")));
    }
    // A content path sent without its leading slash binds the asset the handler wrote, as the handlers root it.
    UObject* Cube = LoadObject<UObject>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    TestTrue(TEXT("Engine/BasicShapes/Cube binds the engine's cube"), Cube && ResolveName(TEXT("Engine/BasicShapes/Cube"), {}) == Cube);
    return true;
}
#endif
