#include "Domains/ControlEditor/McpEditorSupport.h"

#include "Core/Requests/McpUndoLedger.h"
#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.h"
#include "Editor/Transactor.h"
#include "Engine/Blueprint.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace {
// True after a refusal of the step: another caller's, one outside the caller's paths, or one that cannot be applied.
bool RefuseStep(UEngineWireSubsystem *Bridge, const FString &RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                const FTransaction *Step, bool bUndo) {
  const FString Title = Step ? Step->GetContext().Title.ToString() : FString();
  // Undo and redo name no path, so the gateway's path check never sees them, and the editor keeps one history for every
  // caller: a caller held to paths applies only its own step, and of another's it is told neither title nor contents.
  const McpEditorCheckpoint::EStepAccess Access = McpEditorCheckpoint::StepAccess(Step);
  if (Access == McpEditorCheckpoint::EStepAccess::NotCallers) {
    SendStandardErrorResponse(Bridge, Socket, RequestId, TEXT("PATH_NOT_PERMITTED"),
                              FString::Printf(TEXT("The editor's next step to %s was not made by this caller, and a caller "
                                                   "held to paths undoes and redoes only its own. Nothing was %s."),
                                              bUndo ? TEXT("undo") : TEXT("redo"), bUndo ? TEXT("undone") : TEXT("redone")),
                              nullptr);
    return true;
  }
  if (Access == McpEditorCheckpoint::EStepAccess::Outside) {
    SendStandardErrorResponse(Bridge, Socket, RequestId, TEXT("PATH_NOT_PERMITTED"),
                              FString::Printf(TEXT("'%s' also changes objects outside your allowed paths, which are neither "
                                                   "named nor counted. Nothing was %s."),
                                              *Title, bUndo ? TEXT("undone") : TEXT("redone")),
                              nullptr);
    return true;
  }
  if (McpStepRestoresEnum(Step)) {
    SendStandardErrorResponse(Bridge, Socket, RequestId, TEXT("UNDO_WOULD_CRASH"),
                              FString::Printf(TEXT("'%s' holds an enum's saved state (the enum editor records one), and "
                                                   "applying it crashes this engine version (it asserts when it restores the "
                                                   "enum's values). Change the enum back with an edit instead."), *Title),
                              nullptr);
    return true;
  }
  TArray<FString> Dropped;
  if (McpStepWritesDroppedOverride(Step, &Dropped)) {
    SendStandardErrorResponse(Bridge, Socket, RequestId, TEXT("OVERRIDE_DROPPED"),
                              FString::Printf(TEXT("'%s' writes a Blueprint's own copy of the inherited component %s, and a "
                                                   "compile since has dropped that copy (it no longer differed from the "
                                                   "parent's). Applying the step would put back a copy the Blueprint does not "
                                                   "use. Nothing was %s; set the value again with manage_blueprint "
                                                   "set_scs_property."),
                                              *Title, *FString::Join(Dropped, TEXT(", ")), bUndo ? TEXT("undone") : TEXT("redone")),
                              nullptr);
    return true;
  }
  return false;
}

// These handlers used to Exec the console text "Undo" / "Redo", which is not an
// editor command (UNDO and REDO are TRANSACTION subcommands), so every call
// answered "Undo executed" while nothing was undone. Drive the transactor
// directly, name the transaction that moved, and say when there is none.
void RunUndoRedo(UEngineWireSubsystem *Bridge, const FString &RequestId,
                 TSharedPtr<FMcpBridgeWebSocket> Socket, bool bUndo) {
  UTransactor *Trans = GEditor ? GEditor->Trans.Get() : nullptr;
  FText Reason;
  if (!Trans || !(bUndo ? Trans->CanUndo(&Reason) : Trans->CanRedo(&Reason))) {
    const FString Fallback = bUndo ? TEXT("There is no editor transaction to undo.")
                                   : TEXT("There is no undone transaction to redo.");
    // The engine's reason names what cleared or holds the history (the level another caller loaded, a transaction it
    // has open): a caller held to paths is given the plain answer.
    const bool bPlain = Reason.IsEmpty() || McpCapabilityPrincipal::ActiveRequestIsPathRestricted();
    SendStandardErrorResponse(Bridge, Socket, RequestId, bUndo ? TEXT("NOTHING_TO_UNDO") : TEXT("NOTHING_TO_REDO"),
                              bPlain ? Fallback : Reason.ToString(), nullptr);
    return;
  }
  const FString Title = (bUndo ? Trans->GetUndoContext() : Trans->GetRedoContext()).Title.ToString();
  // Every step the call that left the next one made, newest first (the other way round for redo): a call that compiles
  // part way leaves a step per compile (a recipe ten), and one undo took back the last of them, leaving the asset half
  // edited. A step no finished call left, the user's or one of the script that is asking, goes alone.
  const int32 Next = Trans->GetQueueLength() - Trans->GetUndoCount() - (bUndo ? 1 : 0);
  TArray<const FTransaction *> Steps = {Trans->GetTransaction(Next)};
  const FString Call = Steps[0] ? McpUndoLedger::CallOf(Steps[0]->GetContext().TransactionId) : FString();
  for (int32 Index = Next + (bUndo ? -1 : 1); !Call.IsEmpty() && Index >= 0 && Index < Trans->GetQueueLength(); Index += bUndo ? -1 : 1) {
    const FTransaction *More = Trans->GetTransaction(Index);
    if (!More || McpUndoLedger::CallOf(More->GetContext().TransactionId) != Call) {
      break;
    }
    Steps.Add(More);
  }
  // A script that waits lets another call in between its steps: those below that one stay, which the reply says.
  int32 Buried = 0;
  for (int32 Index = Next - Steps.Num(); bUndo && !Call.IsEmpty() && Index >= 0; --Index) {
    const FTransaction *Below = Trans->GetTransaction(Index);
    Buried += Below && McpUndoLedger::CallOf(Below->GetContext().TransactionId) == Call ? 1 : 0;
  }
  // All of them are checked before any is applied, so a refusal leaves no call half undone.
  for (const FTransaction *Step : Steps) {
    if (RefuseStep(Bridge, RequestId, Socket, Step, bUndo)) {
      return;
    }
  }
  // The Blueprints the steps touch, read before they are applied: applying a step can clear the history it lives in
  // (the step is then gone), and what it touched may be collected.
  TArray<TWeakObjectPtr<UBlueprint>> StepBlueprints;
  for (const FTransaction *Step : Steps) {
    TArray<UObject *> Touched;
    if (Step) {
      Step->GetTransactionObjects(Touched);
    }
    for (UObject *Object : Touched) {
      UBlueprint *Own = Cast<UBlueprint>(Object);
      if (UBlueprint *Blueprint = Own ? Own : Object ? Object->GetTypedOuter<UBlueprint>() : nullptr) {
        StepBlueprints.AddUnique(Blueprint);
      }
    }
  }
  int32 Done = 0;
  while (Done < Steps.Num() && (bUndo ? GEditor->UndoTransaction() : GEditor->RedoTransaction())) {
    ++Done;
  }
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("command"), bUndo ? TEXT("Undo") : TEXT("Redo"));
  Resp->SetStringField(TEXT("transaction"), Title);
  if (Steps.Num() > 1) {
    Resp->SetNumberField(TEXT("steps"), Done);
  }
  if (Done < Steps.Num()) {
    SendStandardErrorResponse(Bridge, Socket, RequestId, bUndo ? TEXT("UNDO_FAILED") : TEXT("REDO_FAILED"),
                              FString::Printf(TEXT("The editor refused to %s '%s'%s."), bUndo ? TEXT("undo") : TEXT("redo"), *Title,
                                              Done > 0 ? *FString::Printf(TEXT(" whole: %d of its %d steps are %s"), Done, Steps.Num(),
                                                                          bUndo ? TEXT("undone") : TEXT("redone")) : TEXT("")),
                              Resp);
    return;
  }
  // A Blueprint the step changed is left needing a compile: until then its class and the actors placed from it are
  // as before (a component taken back by undo stayed on placed actors). The engine compiles nothing on undo, and
  // compiling here could clear the history redo needs, so the reply says which ones to compile.
  TArray<FString> Stale;
  for (const TWeakObjectPtr<UBlueprint> &Touched : StepBlueprints) {
    const UBlueprint *Blueprint = Touched.Get();
    if (Blueprint && Blueprint->Status == BS_Dirty) {
      Stale.AddUnique(Blueprint->GetPathName());
    }
  }
  if (Buried > 0) {
    McpHandlerUtils::AppendWarning(Resp, FString::Printf(
        TEXT("%d earlier step(s) of that call lie under another call's in the history and were not undone."), Buried));
  }
  if (Stale.Num() > 0) {
    McpHandlerUtils::AppendWarning(Resp, FString::Printf(
        TEXT("Not compiled since: %s. Until it is compiled (manage_blueprint compile), its class and the actors placed "
             "from it are as they were before this %s."),
        *FString::Join(Stale, TEXT(", ")), bUndo ? TEXT("undo") : TEXT("redo")));
  }
  Bridge->SendAutomationResponse(Socket, RequestId, true,
                                 FString::Printf(TEXT("%s: %s%s"), bUndo ? TEXT("Undid") : TEXT("Redid"), *Title,
                                                 Steps.Num() > 1 ? *FString::Printf(TEXT(" (all %d steps of that call)"), Steps.Num()) : TEXT("")),
                                 Resp, FString());
}
} // namespace

bool UEngineWireSubsystem::HandleControlEditorUndo(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  RunUndoRedo(this, RequestId, Socket, true);
  return true;
}

bool UEngineWireSubsystem::HandleControlEditorRedo(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  RunUndoRedo(this, RequestId, Socket, false);
  return true;
}
