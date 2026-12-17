// McpScriptRollback.cpp — what a script's rollback does not reach (McpScript.h). Undo reverts the steps on the editor's
// undo stack. A step that changed an asset and recorded no transaction (not every handler opens one: adding a
// component to a Blueprint did not) leaves nothing there, so a failed script answered rolledBack true, "Its steps left
// nothing to undo", with the component still on the Blueprint. Each such step's assets are kept, and the script's end
// names them.

#include "Domains/Scripts/McpScript.h"

#include "Core/Journal/McpChangeJournalState.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Misc/PackageName.h"

namespace McpScript
{
FGuid UndoTop()
{
    const UTransBuffer* Trans = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
    const int32 Top = Trans ? Trans->GetQueueLength() - Trans->GetUndoCount() - 1 : INDEX_NONE;
    const FTransaction* Step = Top >= 0 ? Trans->GetTransaction(Top) : nullptr;
    return Step ? Step->GetContext().TransactionId : FGuid();
}

void FRunner::NoteOutsideUndo(uint64 SeqBefore, const FGuid& TopBefore)
{
    if (UndoTop() != TopBefore)
    {
        return; // it left an undo step: the rollback takes that back
    }
    for (const McpChangeJournal::FJournalEntry& Entry : McpChangeJournal::JournalState().Entries)
    {
        if (!Entry.bActor && !Entry.bLevel && Entry.LastSeq > SeqBefore)
        {
            NotUndone.AddUnique(Entry.Path);
        }
    }
}

TArray<FString> LeftByRollback(const FRunner& Runner, const TSharedPtr<FJsonObject>& Undone, const TSharedPtr<FJsonObject>& Result)
{
    // An asset the run created has no undo step either: undo deletes none, and cleanupCall is how those go.
    const TArray<FString> Created = Undone.IsValid() ? McpHandlerUtils::GetStringArrayField(Undone, TEXT("assetsCreatedByRun")) : TArray<FString>();
    const TArray<FString> Left = Runner.NotUndone.FilterByPredicate([&Created](const FString& Package)
    {
        return !Created.ContainsByPredicate([&Package](const FString& Made)
        {
            return Made == Package || FPackageName::ObjectPathToPackageName(Made) == Package;
        });
    });
    if (Left.Num() > 0 && Result.IsValid())
    {
        Result->SetArrayField(TEXT("notUndone"), McpHandlerUtils::ToJsonStringArray(Left));
    }
    return Left;
}
} // namespace McpScript
