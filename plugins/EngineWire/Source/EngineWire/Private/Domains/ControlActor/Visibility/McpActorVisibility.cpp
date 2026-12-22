// control_actor set_visibility: one actor, or many (actorNames) in one undo step.
#include "Domains/ControlActor/McpActorSupport.h"
#include "Foundation/McpScopedEditorTransaction.h"

bool UEngineWireSubsystem::HandleControlActorSetVisibility(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  bool bVisible = true;
  Payload->TryGetBoolField(TEXT("visible"), bVisible);

  // actorNames: many actors in one call and one undo step (hiding seventeen took thirty-four
  // calls, each actor with its own set_actor_collision). Names that matched nothing are listed
  // back, as add_tag lists them; the single-actor replies are unchanged.
  TArray<AActor *> Actors;
  TArray<FString> Missing;
  const bool bMany = McpResolveActorNames(
      Payload, [this](const FString &Name) { return FindActorByName(Name); }, Actors, Missing);
  if (bMany && Actors.Num() == 0) {
    McpSendNoActorNamesFound(this, Socket, RequestId, Missing);
    return true;
  }
  if (!bMany) {
    FString TargetName;
    Payload->TryGetStringField(TEXT("actorName"), TargetName);
    if (TargetName.IsEmpty()) {
      SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                                TEXT("actorName (or actorNames) required"), nullptr);
      return true;
    }
    AActor *Found = FindActorNamedOrReply(TargetName, RequestId, Socket);
    if (!Found)
      return true;
    Actors.Add(Found);
  }

  // The visibility passes on to the actors attached below: one outside the caller's paths is
  // changed by it too, so the call is refused whole before anything changes.
  const TArray<FString> Outside = McpActorsBelowOutside(Actors);
  if (Outside.Num() > 0) {
    TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
    Details->SetArrayField(TEXT("outside"), McpHandlerUtils::ToJsonStringArray(Outside));
    SendStandardErrorResponse(
        this, Socket, RequestId, TEXT("PATH_NOT_PERMITTED"),
        FString::Printf(TEXT("The visibility passes on to the actors attached below, and %s lie "
                             "outside the paths this caller may change: detach them first. "
                             "Nothing changed."),
                        *FString::Join(Outside, TEXT(", "))),
        Details);
    return true;
  }

  // Every scene component is mutated too, and those of the actors attached below (the root passes
  // the visibility on), so each one has to be in the one transaction.
  TArray<UObject *> Undoable;
  for (AActor *Actor : Actors) {
    McpAddActorUndoSet(Actor, Undoable);
    for (AActor *Below : McpActorsBelow(Actor)) {
      McpAddActorUndoSet(Below, Undoable);
    }
  }

  FMcpScopedEditorTransaction Transaction(
      FText::FromString(TEXT("Set Actor Visibility")),
      EMcpMutationDurability::EditorStateOnly, Undoable);

  // The actors that read back as asked are the ones this call changed: the many form names them
  // (affectedActors), which the receipt lists as changes as it lists the single form's actorName.
  TArray<FString> Affected;
  TArray<FString> Mismatched;
  for (AActor *Actor : Actors) {
    if (McpApplyActorVisibility(Actor, bVisible)) {
      Affected.Add(McpActorRef(Actor));
    } else {
      Mismatched.Add(McpActorRef(Actor));
    }
  }

  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  if (bMany) {
    Data->SetBoolField(TEXT("visible"), bVisible);
    Data->SetNumberField(TEXT("updatedActors"), Affected.Num());
    Data->SetArrayField(TEXT("affectedActors"), McpHandlerUtils::ToJsonStringArray(Affected));
    if (Missing.Num() > 0) {
      Data->SetArrayField(TEXT("missing"), McpHandlerUtils::ToJsonStringArray(Missing));
    }
  } else {
    Data->SetBoolField(TEXT("visible"), !Actors[0]->IsHidden());
    Data->SetStringField(TEXT("actorName"), McpActorRef(Actors[0]));
  }
  Transaction.DescribeInto(Data);

  if (Mismatched.Num() > 0) {
    SendStandardErrorResponse(
        this, Socket, RequestId, TEXT("VISIBILITY_MISMATCH"),
        bMany ? FString::Printf(TEXT("Failed to set visibility on: %s"),
                                *FString::Join(Mismatched, TEXT(", ")))
              : FString(TEXT("Failed to set actor visibility")),
        Data);
    return true;
  }

  if (!bMany) {
    McpHandlerUtils::AddVerification(Data, Actors[0]);
  }
  SendAutomationResponse(
      Socket, RequestId, true,
      bMany ? FString::Printf(TEXT("Visibility set on %d actor(s); %d not found"), Affected.Num(),
                              Missing.Num())
            : FString(TEXT("Actor visibility updated")),
      Data);
  return true;
}
