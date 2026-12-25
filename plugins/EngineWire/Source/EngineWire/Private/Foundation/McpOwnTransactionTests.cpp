// McpOwnTransactionTests.cpp — the step a dispatcher hands over (FMcpOwnTransaction::Hand): it is paused across a
// compile or a save and opens again after it with everything recorded anew, a step that changed nothing leaves none in
// the history, and a handler whose change failed takes back the steps it left.

#include "Testing/McpIsolatedTest.h"
#include "Foundation/McpOwnTransaction.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpHandedStepTest, "EngineWire.Foundation.OwnTransaction.HandedStep",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpHandedStepTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    if (!GEditor || !GEditor->Trans)
    {
        AddError(TEXT("No editor transaction buffer; the handed step cannot be proven here."));
        return false;
    }
    GEditor->Trans->Reset(FText::FromString(TEXT("Mcp handed step test")));
    USceneComponent* Probe = NewObject<USceneComponent>(GetTransientPackage(), NAME_None, RF_Transactional);
    const FText Title = FText::FromString(TEXT("Mcp Handed"));
    const auto Record = [Probe]() { Probe->Modify(false); };
    const auto Steps = []() { return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount(); };

    TestFalse(TEXT("nothing is handed at first"), FMcpOwnTransaction::IsHanded());
    {
        const FMcpOwnTransaction::FPause Idle;
        TestEqual(TEXT("a pause with nothing handed opens no step"), Steps(), 0);
    }
    TestFalse(TEXT("and there is nothing to take back"), FMcpOwnTransaction::TakeBackHanded());

    // A change, a compile, a second change: two steps, the second recorded like the first.
    FMcpOwnTransaction::Hand(Title, Record);
    TestTrue(TEXT("a step is handed"), FMcpOwnTransaction::IsHanded() && GEditor->IsTransactionActive());
    Probe->ComponentTags.Add(TEXT("First"));
    {
        const FMcpOwnTransaction::FPause Compile;
        TestFalse(TEXT("no step is open across the compile"), GEditor->IsTransactionActive());
        TestEqual(TEXT("the first change is a kept step"), Steps(), 1);
    }
    TestTrue(TEXT("a step is open again after it"), GEditor->IsTransactionActive());
    Probe->ComponentTags.Add(TEXT("Second"));
    {
        const FMcpOwnTransaction::FPause Save;
        TestEqual(TEXT("the change after the compile is a step of its own"), Steps(), 2);
    }
    FMcpOwnTransaction::EndHanded();
    TestFalse(TEXT("the hand-over is over"), FMcpOwnTransaction::IsHanded() || GEditor->IsTransactionActive());
    TestEqual(TEXT("the step after the save changed nothing and left none"), Steps(), 2);
    TestTrue(TEXT("undo takes the second change back"), GEditor->UndoTransaction() && Probe->ComponentTags.Num() == 1);
    TestTrue(TEXT("and then the first"), GEditor->UndoTransaction() && Probe->ComponentTags.Num() == 0);

    // A handler whose change failed after a compile takes its steps back: none is left, and none can be redone.
    GEditor->Trans->Reset(FText::FromString(TEXT("Mcp handed step test")));
    FMcpOwnTransaction::Hand(Title, Record);
    Probe->ComponentTags.Add(TEXT("Wrong"));
    {
        const FMcpOwnTransaction::FPause Compile;
    }
    TestTrue(TEXT("the steps so far are taken back"), FMcpOwnTransaction::TakeBackHanded());
    TestEqual(TEXT("the change is gone"), Probe->ComponentTags.Num(), 0);
    TestTrue(TEXT("a step is open for what the handler does next"), GEditor->IsTransactionActive());
    {
        // The open step is in the buffer until it ends: looked at across a pause, with none open.
        const FMcpOwnTransaction::FPause Look;
        TestEqual(TEXT("and no step is left, to undo or to redo"), GEditor->Trans->GetQueueLength(), 0);
    }
    Probe->ComponentTags.Add(TEXT("Right"));
    FMcpOwnTransaction::EndHanded();
    TestEqual(TEXT("which is recorded as one step"), Steps(), 1);

    // The same with nothing kept yet (an add that could not seat its widget): what the open step recorded is taken
    // back, and an object it made is undone with it. The object keeps its name, which is the caller's to free.
    FMcpOwnTransaction::Hand(Title, Record);
    USceneComponent* Made = NewObject<USceneComponent>(GetTransientPackage(), NAME_None, RF_Transactional);
    Probe->ComponentTags.Add(TEXT("Unseated"));
    TestTrue(TEXT("an open step is taken back"), FMcpOwnTransaction::TakeBackHanded());
    TestEqual(TEXT("with its change"), Probe->ComponentTags.Num(), 1);
    TestFalse(TEXT("and the object it made"), IsValid(Made));
    FMcpOwnTransaction::EndHanded();
    TestEqual(TEXT("leaving no step of its own"), Steps(), 1);

    // A step someone else has recorded over is not undone in its place.
    FMcpOwnTransaction::Hand(Title, Record);
    Probe->ComponentTags.Add(TEXT("Mine"));
    {
        const FMcpOwnTransaction::FPause Compile;
        const FScopedTransaction Other(FText::FromString(TEXT("Someone Else")));
        Probe->Modify();
        Probe->ComponentTags.Add(TEXT("Theirs"));
    }
    TestFalse(TEXT("another's newer step is left alone"), FMcpOwnTransaction::TakeBackHanded());
    TestEqual(TEXT("and so are the changes"), Probe->ComponentTags.Num(), 3);
    FMcpOwnTransaction::EndHanded();

    // A batch refused part way: an edit inside the step gives its own transaction up without cancelling the one around
    // it, the step is taken back for good, and what the caller then puts right by hand is recorded nowhere.
    GEditor->Trans->Reset(FText::FromString(TEXT("Mcp handed step test")));
    Probe->ComponentTags.Reset();
    FMcpOwnTransaction::Hand(Title, Record);
    Probe->ComponentTags.Add(TEXT("Half"));
    {
        FMcpScopedEditorTransaction Refused(FText::FromString(TEXT("Mcp Refused")), EMcpMutationDurability::EditorStateOnly, {Probe});
        Refused.Cancel();
        FMcpOwnTransaction RefusedToo(FText::FromString(TEXT("Mcp Refused")));
        RefusedToo.Drop();
    }
    TestTrue(TEXT("an edit refused inside the step leaves it open"), GEditor->IsTransactionActive());
    TestTrue(TEXT("and the step is taken back whole"), FMcpOwnTransaction::TakeBackHanded(false));
    TestEqual(TEXT("with the change made before the refusal"), Probe->ComponentTags.Num(), 0);
    TestFalse(TEXT("nothing is handed or open after it"), FMcpOwnTransaction::IsHanded() || GEditor->IsTransactionActive());
    Probe->Modify();
    Probe->ComponentTags.Add(TEXT("ByHand"));
    FMcpOwnTransaction::EndHanded();
    TestEqual(TEXT("so what is put right by hand leaves no step"), GEditor->Trans->GetQueueLength(), 0);

    // An asset is recorded with every object inside it, one that carries no transactional flag included.
    USceneComponent* Inner = NewObject<USceneComponent>(Probe);
    {
        const FMcpOwnTransaction::FHandOver Step(Title, Probe);
        Inner->ComponentTags.Add(TEXT("Inner"));
    }
    TestEqual(TEXT("an edit inside an asset is one step"), Steps(), 1);
    TestTrue(TEXT("and undo reaches the object inside it"), GEditor->UndoTransaction() && Inner->ComponentTags.Num() == 0);
    GEditor->Trans->Reset(FText::FromString(TEXT("Mcp handed step test")));
    return true;
}
#endif
