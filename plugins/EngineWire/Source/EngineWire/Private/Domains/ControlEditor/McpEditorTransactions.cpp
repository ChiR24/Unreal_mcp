#include "Domains/ControlEditor/McpEditorSupport.h"

#include "Editor/Transactor.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace {
// Undo and redo name no path, so the gateway's path check never sees them: a path-limited caller applies a step only
// when it may write every object the step holds (an actor or its component counts as its level's). The selection and
// other editor state live in the transient package, which is no one's content.
TArray<FString> OutsideCaller(const FTransaction *Step) {
  TArray<FString> Out;
  TArray<UObject *> Objects;
  if (Step && McpCapabilityPrincipal::ActiveRequestIsPathRestricted()) {
    Step->GetTransactionObjects(Objects);
  }
  for (const UObject *Object : Objects) {
    if (Object && Object->GetOutermost() != GetTransientPackage() && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Object)) {
      const UActorComponent *Component = Cast<UActorComponent>(Object);
      const AActor *Actor = Component ? Component->GetOwner() : Cast<AActor>(Object);
      Out.AddUnique(Actor ? Actor->GetActorLabel() : Object->GetOutermost()->GetName());
    }
  }
  return Out;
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
    SendStandardErrorResponse(Bridge, Socket, RequestId, bUndo ? TEXT("NOTHING_TO_UNDO") : TEXT("NOTHING_TO_REDO"),
                              Reason.IsEmpty() ? Fallback : Reason.ToString(), nullptr);
    return;
  }
  const FString Title = (bUndo ? Trans->GetUndoContext() : Trans->GetRedoContext()).Title.ToString();
  const FTransaction *Step = Trans->GetTransaction(Trans->GetQueueLength() - Trans->GetUndoCount() - (bUndo ? 1 : 0));
  if (const TArray<FString> Outside = OutsideCaller(Step); !Outside.IsEmpty()) {
    TSharedPtr<FJsonObject> Refused = McpHandlerUtils::CreateResultObject();
    Refused->SetStringField(TEXT("transaction"), Title);
    Refused->SetArrayField(TEXT("outside"), McpHandlerUtils::ToJsonStringArray(Outside));
    SendStandardErrorResponse(Bridge, Socket, RequestId, TEXT("PATH_NOT_PERMITTED"),
                              FString::Printf(TEXT("'%s' changes %d object(s) outside your allowed paths (outside[] names "
                                                   "them). Nothing was %s."),
                                              *Title, Outside.Num(), bUndo ? TEXT("undone") : TEXT("redone")),
                              Refused);
    return;
  }
  if (McpStepRestoresEnum(Step)) {
    SendStandardErrorResponse(Bridge, Socket, RequestId, TEXT("UNDO_WOULD_CRASH"),
                              FString::Printf(TEXT("'%s' holds an enum's saved state (the enum editor records one), and "
                                                   "applying it crashes this engine version (it asserts when it restores the "
                                                   "enum's values). Change the enum back with an edit instead."), *Title),
                              nullptr);
    return;
  }
  const bool bDone = bUndo ? GEditor->UndoTransaction() : GEditor->RedoTransaction();
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("command"), bUndo ? TEXT("Undo") : TEXT("Redo"));
  Resp->SetStringField(TEXT("transaction"), Title);
  if (!bDone) {
    SendStandardErrorResponse(Bridge, Socket, RequestId, bUndo ? TEXT("UNDO_FAILED") : TEXT("REDO_FAILED"),
                              FString::Printf(TEXT("The editor refused to %s '%s'."), bUndo ? TEXT("undo") : TEXT("redo"), *Title),
                              Resp);
    return;
  }
  Bridge->SendAutomationResponse(Socket, RequestId, true,
                                 FString::Printf(TEXT("%s: %s"), bUndo ? TEXT("Undid") : TEXT("Redid"), *Title), Resp,
                                 FString());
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
