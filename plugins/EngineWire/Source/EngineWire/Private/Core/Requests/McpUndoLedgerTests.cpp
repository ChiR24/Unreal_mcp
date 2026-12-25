#include "Testing/McpIsolatedTest.h"
#include "Core/Requests/McpUndoLedger.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Misc/AutomationTest.h"
#include "ScopedTransaction.h"

namespace
{
const FName LedgerTag(TEXT("McpUndoLedgerProbe"));

/** The undo block Describe leaves on a reply that had none (or the handler's own), and its reasonCode. */
FString UndoVerdict(const TSharedPtr<FJsonObject>& Result)
{
    const TSharedPtr<FJsonObject>* Undo = nullptr;
    if (!Result->TryGetObjectField(TEXT("undo"), Undo) || !Undo)
    {
        return TEXT("none");
    }
    bool bUndoable = false;
    (*Undo)->TryGetBoolField(TEXT("undoable"), bUndoable);
    return bUndoable ? TEXT("undoable") : (*Undo)->GetStringField(TEXT("reasonCode"));
}

TSharedPtr<FJsonObject> Claimed()
{
    const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    const TSharedPtr<FJsonObject> Undo = MakeShared<FJsonObject>();
    Undo->SetBoolField(TEXT("undoable"), true);
    Undo->SetStringField(TEXT("transactionScope"), TEXT("Mcp Ledger"));
    Result->SetObjectField(TEXT("undo"), Undo);
    return Result;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpUndoLedgerTest, "EngineWire.Core.UndoLedger.ReadsTheStack",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpUndoLedgerTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    if (!GEditor || !GEditor->Trans)
    {
        AddError(TEXT("No editor transaction buffer; the ledger cannot be proven here."));
        return false;
    }
    GEditor->Trans->Reset(FText::FromString(TEXT("Mcp undo ledger test")));
    USceneComponent* Probe = NewObject<USceneComponent>(GetTransientPackage(), NAME_None, RF_Transactional);

    // A step that changed the probe is kept, and a reply with no undo block is given one.
    McpUndoLedger::Begin(TEXT("ledger-kept"));
    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Mcp Ledger")));
        Probe->Modify();
        Probe->ComponentTags.Add(LedgerTag);
    }
    TSharedPtr<FJsonObject> Silent = MakeShared<FJsonObject>();
    McpUndoLedger::Describe(TEXT("ledger-kept"), Silent);
    McpUndoLedger::End();
    TestEqual(TEXT("a kept step is reported"), UndoVerdict(Silent), FString(TEXT("undoable")));

    // A step that changed nothing is popped by the buffer: the handler's claim is corrected.
    McpUndoLedger::Begin(TEXT("ledger-noop"));
    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Mcp Ledger")));
        Probe->Modify();
    }
    TSharedPtr<FJsonObject> NoOp = Claimed();
    McpUndoLedger::Describe(TEXT("ledger-noop"), NoOp);
    McpUndoLedger::End();
    TestEqual(TEXT("a claim the stack does not back is corrected"), UndoVerdict(NoOp), FString(TEXT("NOTHING_CHANGED")));

    // A request that clears the history says so, even when its handler said nothing.
    McpUndoLedger::Begin(TEXT("ledger-cleared"));
    GEditor->Trans->Reset(FText::FromString(TEXT("Mcp undo ledger test")));
    TSharedPtr<FJsonObject> Cleared = MakeShared<FJsonObject>();
    McpUndoLedger::Describe(TEXT("ledger-cleared"), Cleared);
    McpUndoLedger::End();
    TestEqual(TEXT("a cleared history is reported"), UndoVerdict(Cleared), FString(TEXT("UNDO_HISTORY_CLEARED")));

    // A request that left no step and claimed none is known to have left nothing. The ledger writes no block for it
    // (a read leaves nothing either); the reply says NO_UNDO_STEP when the request changed assets.
    McpUndoLedger::Begin(TEXT("ledger-silent"));
    TSharedPtr<FJsonObject> Nothing = MakeShared<FJsonObject>();
    TestTrue(TEXT("a request that left nothing is known"), McpUndoLedger::Describe(TEXT("ledger-silent"), Nothing));
    McpUndoLedger::End();
    TestEqual(TEXT("and the ledger gives it no block"), UndoVerdict(Nothing), FString(TEXT("none")));

    // An undo or a redo leaves the history at another step and none of its own: it is not "known to have left
    // nothing", so its reply is not told it changed assets outside any undo step.
    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Mcp Ledger")));
        Probe->Modify();
        Probe->ComponentTags.Add(LedgerTag);
    }
    for (const bool bUndo : {true, false})
    {
        McpUndoLedger::Begin(TEXT("ledger-moved"));
        TestTrue(TEXT("the step is applied"), bUndo ? GEditor->UndoTransaction() : GEditor->RedoTransaction());
        TSharedPtr<FJsonObject> Moved = MakeShared<FJsonObject>();
        TestFalse(TEXT("a request that moved the history is not one that left nothing"), McpUndoLedger::Describe(TEXT("ledger-moved"), Moved));
        McpUndoLedger::End();
        TestEqual(TEXT("and it is given no block"), UndoVerdict(Moved), FString(TEXT("none")));
    }

    // Undo takes a call back whole, so each step knows the finished call that left it: a script's step its script. One of
    // the call still running, or one made by hand, belongs to none and is undone alone.
    const auto Change = [Probe]()
    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Mcp Ledger")));
        Probe->Modify();
        Probe->ComponentTags.Add(LedgerTag);
    };
    const auto NewestCall = []() { return McpUndoLedger::CallOf(GEditor->Trans->GetUndoContext().TransactionId); };
    McpUndoLedger::Begin(TEXT("ledger-script#step2"));
    Change();
    TestEqual(TEXT("a step of the call still running belongs to none"), NewestCall(), FString());
    McpUndoLedger::End();
    TestEqual(TEXT("a script's step belongs to its script"), NewestCall(), FString(TEXT("ledger-script")));
    Change();
    TestEqual(TEXT("a step made by hand belongs to none"), NewestCall(), FString());

    // While a transaction is still open nothing is known yet: the handler's word stands, and silence stays silence.
    McpUndoLedger::Begin(TEXT("ledger-open"));
    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Mcp Ledger")));
        Probe->Modify();
        Probe->ComponentTags.Reset();
        TSharedPtr<FJsonObject> Open = MakeShared<FJsonObject>();
        TestFalse(TEXT("what an open transaction leaves is not known"), McpUndoLedger::Describe(TEXT("ledger-open"), Open));
        TestEqual(TEXT("an open transaction is not judged"), UndoVerdict(Open), FString(TEXT("none")));
    }
    McpUndoLedger::End();

    // Most handlers reply inside their open transaction: that reply is held, and sent once it closed with what it kept.
    McpUndoLedger::Begin(TEXT("ledger-held"));
    TSharedPtr<FJsonObject> Held = MakeShared<FJsonObject>();
    bool bSent = false;
    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Mcp Ledger")));
        Probe->Modify();
        Probe->ComponentTags.Add(LedgerTag);
        TestTrue(TEXT("a reply inside an open transaction is held"), McpUndoLedger::Hold(TEXT("ledger-held"), [&Held, &bSent]()
        {
            McpUndoLedger::Describe(TEXT("ledger-held"), Held);
            bSent = true;
        }));
        TestFalse(TEXT("another request's reply is not held"), McpUndoLedger::Hold(TEXT("ledger-other"), []() {}));
    }
    TestFalse(TEXT("nothing is sent before the flush"), bSent);
    McpUndoLedger::Flush();
    McpUndoLedger::End();
    TestTrue(TEXT("the flush sends it"), bSent);
    TestEqual(TEXT("with the step its closed transaction kept"), UndoVerdict(Held), FString(TEXT("undoable")));

    // A request that answers in a later bracket (a script waiting on a step) counts there the steps of its first bracket
    // and the one a step of it left in a bracket of its own, but not the one another call made in between, which waits
    // too and counts its own.
    const auto Tagged = [Probe](const TCHAR* By, const bool bPark)
    {
        McpUndoLedger::Begin(By);
        {
            FScopedTransaction Transaction(FText::FromString(TEXT("Mcp Ledger")));
            Probe->Modify();
            Probe->ComponentTags.Add(LedgerTag);
        }
        if (bPark)
        {
            McpUndoLedger::Park(By);
        }
        McpUndoLedger::End();
    };
    Tagged(TEXT("ledger-waits"), true);
    Tagged(TEXT("ledger-waits#step2"), false);
    Tagged(TEXT("ledger-between"), true);
    McpUndoLedger::Begin(TEXT("ledger-waits"));
    TSharedPtr<FJsonObject> Resumed = MakeShared<FJsonObject>();
    McpUndoLedger::Describe(TEXT("ledger-waits"), Resumed);
    McpUndoLedger::End();
    TestEqual(TEXT("its steps across its brackets are reported"), UndoVerdict(Resumed), FString(TEXT("undoable")));
    McpUndoLedger::Begin(TEXT("ledger-between"));
    TSharedPtr<FJsonObject> Between = MakeShared<FJsonObject>();
    McpUndoLedger::Describe(TEXT("ledger-between"), Between);
    McpUndoLedger::End();
    TestEqual(TEXT("the other waiting call's step is reported"), UndoVerdict(Between), FString(TEXT("undoable")));
    // Whose each is, newest first: undo takes the other call's alone, then the two of the one that waited together.
    const auto CallAt = [](const int32 FromTop)
    {
        return McpUndoLedger::CallOf(GEditor->Trans->GetTransaction(GEditor->Trans->GetQueueLength() - 1 - FromTop)->GetContext().TransactionId);
    };
    TestEqual(TEXT("the newest is the other call's"), CallAt(0), FString(TEXT("ledger-between")));
    TestEqual(TEXT("the one below is of a step of the call that waited"), CallAt(1), FString(TEXT("ledger-waits")));
    TestEqual(TEXT("and so is the one below that, of the call itself"), CallAt(2), FString(TEXT("ledger-waits")));

    // Another request's reply is never touched.
    TSharedPtr<FJsonObject> Other = MakeShared<FJsonObject>();
    McpUndoLedger::Describe(TEXT("ledger-other"), Other);
    TestEqual(TEXT("only the recorded request is described"), UndoVerdict(Other), FString(TEXT("none")));

    GEditor->Trans->Reset(FText::FromString(TEXT("Mcp undo ledger test")));
    return true;
}
#endif
