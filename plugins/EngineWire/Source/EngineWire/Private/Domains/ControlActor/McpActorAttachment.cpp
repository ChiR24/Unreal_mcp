#include "Domains/ControlActor/McpActorSupport.h"
#include "Foundation/BridgeHelpers/Actors/McpActorLevels.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Foundation/McpScopedEditorTransaction.h"

namespace {
constexpr int32 MaxAttachChildren = 1000;
}

// childActors: many children onto one parent in one call and one undo step (a street's houses under Buildings, a
// room's tiles under the room), each through the single attach below, so each behaves as one attach does.
static bool AttachMany(UEngineWireSubsystem &Self, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
                       const TArray<TSharedPtr<FJsonValue>> &Children, TSharedPtr<FMcpBridgeWebSocket> Socket,
                       TFunctionRef<void(const FString &, const TSharedPtr<FJsonObject> &)> AttachOne) {
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Attach Actors")), EMcpMutationDurability::EditorStateOnly,
                                          {});
  TArray<FString> Attached;
  TArray<TSharedPtr<FJsonValue>> Failed;
  for (int32 Index = 0; Index < Children.Num(); ++Index) {
    const FString Child = Children[Index].IsValid() ? Children[Index]->AsString() : FString();
    TSharedPtr<FJsonObject> One = MakeShared<FJsonObject>();
    One->Values = Payload->Values;
    One->RemoveField(TEXT("childActors"));
    One->SetStringField(TEXT("childActor"), Child);
    const FString OneId = FString::Printf(TEXT("%s#attach%d"), *RequestId, Index);
    const FMcpCapturedResponse Reply = McpCaptureResponse(OneId, [&] { AttachOne(OneId, One); });
    if (Reply.bSuccess) {
      Attached.Add(Child);
      continue;
    }
    TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("childActor"), Child);
    Row->SetStringField(TEXT("errorCode"), Reply.ErrorCode);
    Row->SetStringField(TEXT("error"), Reply.Message);
    Failed.Add(MakeShared<FJsonValueObject>(Row));
  }
  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetStringField(TEXT("parent"), Payload->GetStringField(TEXT("parentActor")));
  Data->SetArrayField(TEXT("attachedActors"), McpHandlerUtils::ToJsonStringArray(Attached));
  Data->SetArrayField(TEXT("failed"), Failed);
  Data->SetArrayField(TEXT("affectedActors"), McpHandlerUtils::ToJsonStringArray(Attached));
  Transaction.DescribeInto(Data);
  const FString Message = FString::Printf(TEXT("Attached %d of %d actor(s) to %s"), Attached.Num(), Children.Num(),
                                          *Payload->GetStringField(TEXT("parentActor")));
  Self.SendAutomationResponse(Socket, RequestId, Failed.Num() == 0, Message, Data,
                              Failed.Num() == 0 ? FString() : FString(TEXT("ATTACH_INCOMPLETE")));
  return true;
}

bool UEngineWireSubsystem::HandleControlActorAttach(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString ChildName;
  Payload->TryGetStringField(TEXT("childActor"), ChildName);
  FString ParentName;
  Payload->TryGetStringField(TEXT("parentActor"), ParentName);
  const TArray<TSharedPtr<FJsonValue>> *Children = nullptr;
  const bool bMany = Payload->TryGetArrayField(TEXT("childActors"), Children);
  if (bMany && !ChildName.IsEmpty()) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              TEXT("Send childActor or childActors, not both"), nullptr);
    return true;
  }
  if (bMany && (Children->Num() == 0 || Children->Num() > MaxAttachChildren || ParentName.IsEmpty())) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              FString::Printf(TEXT("childActors takes 1-%d names, with parentActor"), MaxAttachChildren),
                              nullptr);
    return true;
  }
  if (bMany) {
    return AttachMany(*this, RequestId, Payload, *Children, Socket,
                      [this, &Socket](const FString &OneId, const TSharedPtr<FJsonObject> &One) {
                        HandleControlActorAttach(OneId, One, Socket);
                      });
  }
  if (ChildName.IsEmpty() || ParentName.IsEmpty()) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              TEXT("childActor (or childActors) and parentActor required"), nullptr);
    return true;
  }

  AActor *Child = FindActorByName(ChildName);
  AActor *Parent = FindActorByName(ParentName);
  if (!Child || !Parent) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("ACTOR_NOT_FOUND"),
                              FString::Printf(TEXT("No actor named %s"), Child ? *ParentName : *ChildName), nullptr);
    return true;
  }

  if (Child == Parent) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("CYCLE_DETECTED"),
                              TEXT("Cannot attach actor to itself"), nullptr);
    return true;
  }
  FString OtherLevel;
  if (!McpCanHangInLevel(Child->GetLevel(), Child->GetActorLabel(), *Parent,
                         TEXT("Move one into the other's level first (manage_level move_actors_to_level)."), OtherLevel)) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("DIFFERENT_LEVELS"), OtherLevel, nullptr);
    return true;
  }

  // A prop in a hand rides a bone or socket of one of the parent's components, not the actor's root.
  FString ComponentName;
  Payload->TryGetStringField(TEXT("componentName"), ComponentName);
  FString SocketText;
  Payload->TryGetStringField(TEXT("socketName"), SocketText);
  const FName SocketName = SocketText.IsEmpty() ? NAME_None : FName(*SocketText);
  USceneComponent *ChildRoot = Child->GetRootComponent();
  USceneComponent *ParentRoot = ComponentName.IsEmpty()
                                    ? Parent->GetRootComponent()
                                    : Cast<USceneComponent>(FindComponentByName(Parent, ComponentName));
  if (!ChildRoot || !ParentRoot) {
    const FString Why = ComponentName.IsEmpty()
                            ? FString(TEXT("Actor missing root component"))
                            : FString::Printf(TEXT("%s has no scene component named %s"), *ParentName, *ComponentName);
    SendStandardErrorResponse(this, Socket, RequestId,
                              ComponentName.IsEmpty() ? TEXT("ROOT_MISSING") : TEXT("COMPONENT_NOT_FOUND"), Why,
                              nullptr);
    return true;
  }
  if (!SocketName.IsNone() && !ParentRoot->DoesSocketExist(SocketName)) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("SOCKET_NOT_FOUND"),
                              FString::Printf(TEXT("%s has no bone or socket named %s"), *ParentRoot->GetName(),
                                              *SocketText),
                              nullptr);
    return true;
  }
  bool bSnap = false;
  Payload->TryGetBoolField(TEXT("snapToTarget"), bSnap);

  // Modify alone left nothing for undo to take back (detach had the same gap): the attach records the child, its
  // root, the new parent component and any old one, whose child lists change too.
  TArray<UObject *> Undoable{Child, ChildRoot, ParentRoot};
  if (USceneComponent *OldParent = ChildRoot->GetAttachParent()) {
    Undoable.AddUnique(OldParent);
  }
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Attach Actor")), EMcpMutationDurability::EditorStateOnly,
                                          Undoable);
  ChildRoot->AttachToComponent(ParentRoot,
                               bSnap ? FAttachmentTransformRules::SnapToTargetNotIncludingScale
                                     : FAttachmentTransformRules::KeepWorldTransform,
                               SocketName);
  if (bSnap) {
    // Offsets are in the bone's or socket's space, which is how a grip is tuned.
    ChildRoot->SetRelativeLocationAndRotation(
        ExtractVectorField(Payload, TEXT("relativeLocation"), FVector::ZeroVector),
        ExtractRotatorField(Payload, TEXT("relativeRotation"), FRotator::ZeroRotator));
  }
  Child->SetOwner(Parent);
  Child->MarkPackageDirty();
  Parent->MarkPackageDirty();

  const bool bAttached = Child->GetRootComponent() &&
                         Child->GetRootComponent()->GetAttachParent() == ParentRoot &&
                         Child->GetRootComponent()->GetAttachSocketName() == SocketName;

  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetStringField(TEXT("child"), McpActorRef(Child));
  Data->SetStringField(TEXT("parent"), McpActorRef(Parent));
  Data->SetStringField(TEXT("parentComponent"), ParentRoot->GetName());
  if (!SocketName.IsNone()) Data->SetStringField(TEXT("socketName"), SocketText);
  Data->SetBoolField(TEXT("attached"), bAttached);

  if (!bAttached) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("ATTACH_FAILED"),
                              TEXT("Failed to attach actor"), Data);
    return true;
  }

	McpHandlerUtils::AddVerification(Data, Child);

	SendAutomationResponse(Socket, RequestId, true, TEXT("Actor attached"), Data);
  return true;
}

bool UEngineWireSubsystem::HandleControlActorDetach(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  AActor *Found = FindActorOrReply(Payload, RequestId, Socket);
  if (!Found)
    return true;

  USceneComponent *RootComp = Found->GetRootComponent();
  if (!RootComp || !RootComp->GetAttachParent()) {
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetStringField(TEXT("actorName"), McpActorRef(Found));
    Resp->SetBoolField(TEXT("detached"), false);
    Resp->SetStringField(TEXT("note"), TEXT("Actor was not attached"));
    SendAutomationResponse(Socket, RequestId, true,
                           TEXT("Actor already detached"), Resp, FString());
    return true;
  }

  // Modify alone left nothing for undo to take back: the detach now records its actor, root and old parent.
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Detach Actor")), EMcpMutationDurability::EditorStateOnly,
                                          {Found, RootComp, RootComp->GetAttachParent()});
  RootComp->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
  Found->SetOwner(nullptr);
  Found->MarkPackageDirty();

  const bool bDetached = (RootComp->GetAttachParent() == nullptr);

  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetStringField(TEXT("actorName"), McpActorRef(Found));
  Data->SetBoolField(TEXT("detached"), bDetached);

  if (!bDetached) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("DETACH_FAILED"),
                              TEXT("Failed to detach actor"), Data);
    return true;
  }

	McpHandlerUtils::AddVerification(Data, Found);

	SendAutomationResponse(Socket, RequestId, true, TEXT("Actor detached"), Data);
  return true;
}
