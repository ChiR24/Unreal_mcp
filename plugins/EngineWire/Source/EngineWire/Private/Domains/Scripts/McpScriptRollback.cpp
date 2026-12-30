// McpScriptRollback.cpp — what a script's rollback does not reach (McpScript.h). Undo reverts the steps on the editor's
// undo stack. A step that changed an asset and recorded no transaction (not every handler opens one: adding a
// component to a Blueprint did not) leaves nothing there, so a failed script answered rolledBack true, "Its steps left
// nothing to undo", with the component still on the Blueprint. Each such step's assets are kept, and the script's end
// names them. A refused step, and one that set what was there, had a step that held the edit and kept nothing: no change.
// Undo reaches the editor's copy alone, not the file a step had saved: a failed script's half was back once the editor was
// closed without saving, and the reply had said all was undone. What undo took back whole is saved again.

#include "Domains/Scripts/McpScript.h"

#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpReplyJudge.h"
#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "EngineWireSubsystem.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperations.h"
#include "UObject/Package.h"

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
    for (const FString& Package : McpChangeJournal::ChangedOutsideUndo(SeqBefore))
    {
        NotUndone.AddUnique(Package);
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

TArray<FString> FilesLeftByRollback(const FRunner& Runner, const McpEditorCheckpoint::FRunFiles& Files, const TSharedPtr<FJsonObject>& Result)
{
    TArray<FString> Left;
    for (const auto& Saved : Files.Saved)
    {
        const FString Name = Saved.Key.ToString();
        UPackage* const Package = Saved.Value.Get();
        const bool bSame = Package && Package->GetFName() == Saved.Key;
        const bool bCreated = Files.Created.Contains(Saved.Key);
        const bool bExists = FPackageName::DoesPackageExist(Name);
        // A new asset can need cleanup without needing a reload: no edit since its first save was undone.
        const bool bAsSaved = bExists && bSame && !Package->IsDirty() && !Files.Undone.Contains(Saved.Value);
        if (bAsSaved || (bCreated && !bExists))
        {
            continue;
        }
        const FString Of = McpReplyJudge::AnswersTo(Name);
        const bool bWhole = bExists && bSame && !bCreated && Files.Undone.Contains(Saved.Value) && !Files.Unsafe.Contains(Saved.Key) &&
            !Runner.bDeferred && !Runner.bOutside && !Runner.NotUndone.Contains(Name) && !Package->ContainsMap() && Of == Name;
        if (!bWhole || !McpSafeAssetSave(Package))
        {
            Left.AddUnique(Of);
        }
    }
    if (Left.Num() > 0 && Result.IsValid())
    {
        Result->SetArrayField(TEXT("filesNotUndone"), McpHandlerUtils::ToJsonStringArray(Left));
    }
    return Left;
}

FMcpCapturedResponse RestorePoint(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TCHAR* Op, McpEditorCheckpoint::FRunFiles* Files)
{
    const FString Id = RequestId + TEXT("#restore-") + Op;
    TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("op"), Op);
    Payload->SetStringField(TEXT("label"), TEXT("run_script"));
    return McpCaptureResponse(Id, [&] { McpEditorCheckpoint::Handle(&Subsystem, Id, Payload, nullptr, RequestId, Files); });
}

// What the script's answer says of its rollback: whether assets it created, changes undo does not reach (bLeft) or files (bFiles) stay.
static FString SayRollback(const FRunner& Runner, const FMcpCapturedResponse& Undone, const bool bCreated, const bool bLeft, const bool bFiles)
{
    // What the rollback took back, not what ran: a script of reads ran steps and changed nothing.
    const TArray<TSharedPtr<FJsonValue>>* UndoneSteps = nullptr;
    const bool bUndid = Undone.Result.IsValid() && Undone.Result->TryGetArrayField(TEXT("undone"), UndoneSteps) && UndoneSteps &&
                        UndoneSteps->Num() > 0;
    const bool bAnyStep = Runner.Steps.ContainsByPredicate([](const FStep& Step) { return Step.bSuccess; });
    const TCHAR* const After = Runner.bDeferred ? TEXT(" Undo reached the steps before it, not that step's work.")
                        : Undone.ErrorCode == TEXT("PIE_ACTIVE") ? TEXT(" Play is running, where undo does not reach: what the script did to the running game ends with it, what it changed in the editor before stays.")
                        : !Undone.bSuccess ? TEXT(" It could not all be undone: rollback says why.")
                        : bCreated ? TEXT(" Undo reverted the rest, but the assets the script created stay: cleanupCall deletes them.")
                        : Runner.bOutside ? TEXT(" Undo reverted the steps it reached; a step that answered later did its work outside them, so read back what it made.")
                        : bLeft ? TEXT(" Undo does not reach what its steps changed outside any undo step: the assets in notUndone stay as they left them, so read those back.")
                        : bUndid ? TEXT(" What the script changed was undone.")
                        : bAnyStep ? TEXT(" Its steps left nothing to undo.")
                        : TEXT(" Nothing had changed.");
    return FString(After) + (bFiles ? TEXT(" The files of filesNotUndone still hold what the script saved, whole, while the editor holds them half undone: asset.process_asset process reload with those assetPaths and discardUnsaved true reads them again, control_editor.save_all writes what the editor holds now.") : TEXT(""));
}

FString TakeBack(UEngineWireSubsystem& Subsystem, const FRunner& Runner, const FString& RequestId, const TSharedPtr<FJsonObject>& Result)
{
    McpEditorCheckpoint::FRunFiles Saved;
    const FMcpCapturedResponse Undone = RestorePoint(Subsystem, RequestId, TEXT("rollback"), &Saved);
    RestorePoint(Subsystem, RequestId, TEXT("end"));
    const TSharedPtr<FJsonObject>* Cleanup = nullptr;
    const bool bCreated = Undone.Result.IsValid() && Undone.Result->TryGetObjectField(TEXT("cleanupCall"), Cleanup) && Cleanup;
    if (bCreated)
    {
        Result->SetObjectField(TEXT("cleanupCall"), *Cleanup);
    }
    // Rolled back only when nothing the script did is left: undo deletes no asset, stops no step still running and may not
    // reach what a step that answered outside any request's brackets made.
    const bool bLeft = LeftByRollback(Runner, Undone.Result, Result).Num() > 0; // changed with no undo step: named in notUndone
    const bool bFiles = Undone.bSuccess && FilesLeftByRollback(Runner, Saved, Result).Num() > 0; // saved, then undone: named in filesNotUndone
    Result->SetBoolField(TEXT("rolledBack"), Undone.bSuccess && !Runner.bDeferred && !Runner.bOutside && !bCreated && !bLeft && !bFiles);
    Result->SetStringField(TEXT("rollback"), Undone.Message);
    return SayRollback(Runner, Undone, bCreated, bLeft, bFiles);
}
} // namespace McpScript
