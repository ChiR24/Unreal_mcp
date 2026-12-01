// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for claims about a list element read by position (McpWriteMineCandidates.cpp, FixedPositions): over
// calls whose list held different numbers, Nodes[1] is a different element each time and no constant is kept for it;
// over lists of one length it is. A reply's own constant is not kept at all, nor a transient property's value.

#include "Domains/Debug/WriteContracts/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
using namespace McpWriteContracts;

TArray<FStoredSample> Graphs(bool bSameLength)
{
    TArray<FStoredSample> Out;
    for (int32 I = 0; I < 10; ++I)
    {
        FStoredSample& Sample = Out.AddDefaulted_GetRef();
        Sample.Vars.Add(TEXT("in.blueprintPath"), MakeShared<FJsonValueString>(FString::Printf(TEXT("/Game/BP_%d"), I)));
        Sample.Vars.Add(TEXT("@in.blueprintPath/@exists"), MakeShared<FJsonValueBoolean>(true));
        Sample.Vars.Add(TEXT("out.warningCount"), MakeShared<FJsonValueNumber>(0));
        Sample.Signature = 700 + I;
        FStoredObject& Object = Sample.Objects.AddDefaulted_GetRef();
        Object.Key = TEXT("@in.blueprintPath");
        Object.Path = FString::Printf(TEXT("/Game/BP_%d.BP_%d"), I, I);
        Object.Set.Add(TEXT("Nodes#"), MakeShared<FJsonValueNumber>(bSameLength ? 3 : 2 + I % 3));
        Object.Set.Add(TEXT("Nodes[1].EnabledState"), MakeShared<FJsonValueString>(TEXT("Enabled")));
        Object.Set.Add(TEXT("Mode"), MakeShared<FJsonValueString>(TEXT("Complex")));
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
    // A transient property is the editor's state, never a write's: a Blueprint's compile status is left out, what a
    // call writes into a mesh's collision is kept.
    TestTrue(TEXT("a Blueprint's Status is transient"), Mining::IsTransientState(TEXT("/Script/Engine.Blueprint#1"), TEXT("Status")));
    TestTrue(TEXT("an actor's GUID is an identity, not a write"), Mining::IsTransientState(TEXT("/Script/Engine.StaticMeshActor#1"), TEXT("ActorGuid.A")));
    TestFalse(TEXT("its parent class is not"), Mining::IsTransientState(TEXT("/Script/Engine.Blueprint#1"), TEXT("ParentClass")));
    TestFalse(TEXT("collision under an instanced body setup is not"), Mining::IsTransientState(
        TEXT("/Script/GeometryFramework.DynamicMeshActor#1"), TEXT("DynamicMeshComponent.MeshBodySetup.CollisionTraceFlag")));
    return true;
}
#endif
