#include "Domains/ControlActor/McpActorSupport.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"

bool UEngineWireSubsystem::HandleControlActorFindByTag(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString TagValue;
  if (!McpReadRequiredField(this, Socket, RequestId, Payload, TEXT("tag"), TagValue))
    return true;

  // Security: Validate tag format - reject path traversal attempts
  if (TagValue.Contains(TEXT("..")) || TagValue.Contains(TEXT("\\")) || TagValue.Contains(TEXT("/"))) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              FString::Printf(TEXT("Invalid tag: '%s'. Path separators and traversal characters are not allowed."), *TagValue), nullptr);
    return true;
  }

  FName TagName(*TagValue);
  TArray<TSharedPtr<FJsonValue>> Matches;

  // The PIE world while a play session runs, as find_by_name and find_by_class
  // do: UEditorActorSubsystem::GetAllLevelActors() refuses during PIE, so this
  // answered "0 found" for tagged actors that were right there.
  UWorld *QueryWorld = McpHandlerUtils::GetPlayOrEditorWorld();
  if (!QueryWorld) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("NO_WORLD"),
                              TEXT("No editor or play world is loaded"), nullptr);
    return true;
  }
  for (TActorIterator<AActor> It(QueryWorld); It; ++It) {
    AActor *Actor = *It;
    const bool bMatches = Actor && Actor->ActorHasTag(TagName) && McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor);
    if (bMatches) {
      Matches.Add(MakeShared<FJsonValueObject>(McpFindRow(Actor)));
    }
  }

  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  const int32 Total = McpCapFindRows(Payload, Matches, Data);
  Data->SetArrayField(TEXT("actors"), Matches);
  Data->SetNumberField(TEXT("count"), Matches.Num());
  SendStandardSuccessResponse(this, Socket, RequestId,
                              Total > Matches.Num()
                                  ? FString::Printf(TEXT("Found %d actors tagged %s; the first %d are listed"), Total, *TagValue, Matches.Num())
                                  : FString::Printf(TEXT("Found %d actors tagged %s"), Total, *TagValue),
                              Data);
  return true;
}

// Many actors at once: a level built programmatically is full of deliberate
// compositions (a cloud of three spheres, a castle bedded into its base), and
// marking each one mcp.placement.ok took one call per actor, as unmarking 576 of
// them did. False when the call has no actorNames.
static bool McpTagMany(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
                       const TSharedPtr<FMcpBridgeWebSocket> &Socket,
                       TFunctionRef<AActor *(const FString &)> Find, bool bRemove) {
  FString TagValue;
  Payload->TryGetStringField(TEXT("tag"), TagValue);
  TArray<AActor *> Actors;
  TArray<FString> Missing;
  if (TagValue.IsEmpty() || !McpResolveActorNames(Payload, Find, Actors, Missing)) {
    return false;
  }
  // None found answered success, "Tag applied to 0 actor(s)".
  if (Actors.Num() == 0) {
    McpSendNoActorNamesFound(Bridge, Socket, RequestId, Missing);
    return true;
  }
  const FName TagName(*TagValue);
  // The reply names every actor it changed, so the receipt's changes[] lists them
  // (the single form names actorName; the many form named no actor at all).
  TArray<UObject *> Targets;
  TArray<FString> Affected;
  for (AActor *Actor : Actors) {
    if (!bRemove || Actor->Tags.Contains(TagName)) {
      Targets.Add(Actor);
      Affected.Add(McpActorRef(Actor));
    }
  }
  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetStringField(TEXT("tag"), TagName.ToString());
  Data->SetNumberField(bRemove ? TEXT("untaggedCount") : TEXT("taggedCount"), Targets.Num());
  Data->SetArrayField(TEXT("affectedActors"), McpHandlerUtils::ToJsonStringArray(Affected));
  if (Missing.Num() > 0) {
    Data->SetArrayField(TEXT("missing"), McpHandlerUtils::ToJsonStringArray(Missing));
  }
  if (Targets.Num() > 0) {
    FMcpScopedEditorTransaction Transaction(FText::FromString(bRemove ? TEXT("Remove Actor Tag") : TEXT("Add Actor Tag")),
                                            EMcpMutationDurability::EditorStateOnly, Targets);
    for (UObject *Target : Targets) {
      AActor *Actor = CastChecked<AActor>(Target);
      if (bRemove) {
        Actor->Tags.Remove(TagName);
      } else {
        Actor->Tags.AddUnique(TagName);
      }
      Actor->MarkPackageDirty();
    }
    Transaction.DescribeInto(Data);
  }
  Bridge->SendAutomationResponse(
      Socket, RequestId, true,
      bRemove ? FString::Printf(TEXT("Tag removed from %d actor(s); %d did not have it, %d not found"), Targets.Num(),
                                Actors.Num() - Targets.Num(), Missing.Num())
              : FString::Printf(TEXT("Tag applied to %d actor(s); %d not found"), Actors.Num(), Missing.Num()),
      Data);
  return true;
}

bool UEngineWireSubsystem::HandleControlActorAddTag(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  if (McpTagMany(this, RequestId, Payload, Socket, [this](const FString &Name) { return FindActorByName(Name); }, false)) {
    return true;
  }
  FString TargetName;
  Payload->TryGetStringField(TEXT("actorName"), TargetName);
  FString TagValue;
  Payload->TryGetStringField(TEXT("tag"), TagValue);

  if (TargetName.IsEmpty() || TagValue.IsEmpty()) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              TEXT("actorName (or actorNames) and tag required"), nullptr);
    return true;
  }

  AActor *Found = FindActorNamedOrReply(TargetName, RequestId, Socket);
  if (!Found)
    return true;

  const FName TagName(*TagValue);
  const bool bAlreadyHad = Found->Tags.Contains(TagName);

  FMcpScopedEditorTransaction Transaction(
      FText::FromString(TEXT("Add Actor Tag")),
      EMcpMutationDurability::EditorStateOnly, TArray<UObject*>{Found});

  Found->Tags.AddUnique(TagName);
  Found->MarkPackageDirty();

  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetBoolField(TEXT("wasPresent"), bAlreadyHad);
  Data->SetStringField(TEXT("actorName"), McpActorRef(Found));
  Data->SetStringField(TEXT("tag"), TagName.ToString());
  Transaction.DescribeInto(Data);

	McpHandlerUtils::AddVerification(Data, Found);

	SendAutomationResponse(Socket, RequestId, true, TEXT("Tag applied to actor"), Data);
  return true;
}
bool UEngineWireSubsystem::HandleControlActorRemoveTag(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  if (McpTagMany(this, RequestId, Payload, Socket, [this](const FString &Name) { return FindActorByName(Name); }, true)) {
    return true;
  }
  FString TargetName;
  Payload->TryGetStringField(TEXT("actorName"), TargetName);
  FString TagValue;
  Payload->TryGetStringField(TEXT("tag"), TagValue);
  if (TargetName.IsEmpty() || TagValue.IsEmpty()) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              TEXT("actorName (or actorNames) and tag required"), nullptr);
    return true;
  }

  AActor *Found = FindActorNamedOrReply(TargetName, RequestId, Socket);
  if (!Found)
    return true;

  const FName TagName(*TagValue);
  if (!Found->Tags.Contains(TagName)) {
    // Idempotent success
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetBoolField(TEXT("wasPresent"), false);
    Resp->SetStringField(TEXT("actorName"), McpActorRef(Found));
    Resp->SetStringField(TEXT("tag"), TagValue);
    SendAutomationResponse(Socket, RequestId, true,
                           TEXT("Tag not present (idempotent)"), Resp,
                           FString());
    return true;
  }

  FMcpScopedEditorTransaction Transaction(
      FText::FromString(TEXT("Remove Actor Tag")),
      EMcpMutationDurability::EditorStateOnly, TArray<UObject*>{Found});

  Found->Tags.Remove(TagName);
  Found->MarkPackageDirty();

  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetBoolField(TEXT("wasPresent"), true);
  Data->SetStringField(TEXT("actorName"), McpActorRef(Found));
  Data->SetStringField(TEXT("tag"), TagValue);
  Transaction.DescribeInto(Data);

	McpHandlerUtils::AddVerification(Data, Found);

	SendAutomationResponse(Socket, RequestId, true, TEXT("Tag removed from actor"), Data);
  return true;
}

// Files placed actors under an outliner folder ("" or "None" is the root): only a spawn could file one, so a level
// built call by call stayed one flat list.
bool UEngineWireSubsystem::HandleControlActorSetFolder(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Folder;
  if (!Payload->TryGetStringField(TEXT("folder"), Folder)) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              TEXT("folder required: an outliner folder path (Level/Signs), or \"\" for the root"), nullptr);
    return true;
  }
  TArray<AActor *> Actors;
  TArray<FString> Missing;
  FString Single;
  if (!McpResolveActorNames(Payload, [this](const FString &Name) { return FindActorByName(Name); }, Actors, Missing) &&
      Payload->TryGetStringField(TEXT("actorName"), Single) && !Single.IsEmpty()) {
    if (AActor *Found = FindActorByName(Single)) Actors.Add(Found); else Missing.Add(Single);
  }
  if (Actors.Num() == 0) {
    if (Missing.Num() > 0) {
      McpSendNoActorNamesFound(this, Socket, RequestId, Missing);
    } else {
      SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                                TEXT("actorName (or actorNames) required"), nullptr);
    }
    return true;
  }
  TArray<UObject *> Targets;
  for (AActor *Actor : Actors) {
    Targets.Add(Actor);
  }
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Set Actor Folder")),
                                          EMcpMutationDurability::EditorStateOnly, Targets);
  // FName("") and FName("None") are both NAME_None: the root.
  const FName FolderPath(*Folder);
  TArray<FString> Affected;
  for (AActor *Actor : Actors) {
    Actor->SetFolderPath(FolderPath);
    Actor->MarkPackageDirty();
    Affected.Add(McpActorRef(Actor));
  }
  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetStringField(TEXT("folder"), FolderPath.IsNone() ? FString() : FolderPath.ToString());
  Data->SetNumberField(TEXT("movedCount"), Actors.Num());
  Data->SetArrayField(TEXT("affectedActors"), McpHandlerUtils::ToJsonStringArray(Affected));
  if (Missing.Num() > 0) {
    Data->SetArrayField(TEXT("missing"), McpHandlerUtils::ToJsonStringArray(Missing));
  }
  Transaction.DescribeInto(Data);
  SendAutomationResponse(Socket, RequestId, true,
                         FString::Printf(TEXT("%d actor(s) moved to %s; %d not found"), Actors.Num(),
                                         FolderPath.IsNone() ? TEXT("the root") : *Folder, Missing.Num()),
                         Data);
  return true;
}

// Outliner folder and tags need no handler of their own.
void McpApplySpawnOrganisation(AActor *Actor, const TSharedPtr<FJsonObject> &Payload) {
  FString Folder;
  if (Actor && Payload->TryGetStringField(TEXT("folder"), Folder) && !Folder.IsEmpty()) {
    Actor->SetFolderPath(FName(*Folder));
  }
  const TArray<TSharedPtr<FJsonValue>> *Tags = nullptr;
  if (Actor && Payload->TryGetArrayField(TEXT("tags"), Tags)) {
    for (const TSharedPtr<FJsonValue> &Tag : *Tags) {
      const FString TagName = Tag.IsValid() ? Tag->AsString() : FString();
      if (!TagName.IsEmpty()) {
        Actor->Tags.AddUnique(FName(*TagName));
      }
    }
  }
}
