// McpActorSpawnOne.cpp — one actor with what an item of a batch may carry beside its place and name: its Blueprint variables,
// properties, material and parent. A single spawn refused them, and one placed actor took two or three calls. It is run as a
// batch of one, by the same steps, and answered as the one actor it is.

#include "Domains/ControlActor/McpActorSupport.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"

void McpSortSpawnProperties(AActor *Actor, const TSharedPtr<FJsonObject> &Item) {
  const TSharedPtr<FJsonObject> *Properties = nullptr, *Variables = nullptr;
  USceneComponent *Root = Actor ? Actor->GetRootComponent() : nullptr;
  if (!Actor || Item->HasField(TEXT("componentName")) || !Item->TryGetObjectField(TEXT("properties"), Properties)) {
    return;
  }
  const TSharedRef<FJsonObject> Own = MakeShared<FJsonObject>();
  if (Item->TryGetObjectField(TEXT("variables"), Variables)) {
    Own->Values = (*Variables)->Values;
  }
  TArray<FString> Moved;
  for (const auto &Pair : (*Properties)->Values) {
    const FString Name(*Pair.Key);
    void *Container = nullptr;
    FString Path, Error;
    if (!Own->HasField(Name) && Actor->GetClass()->FindPropertyByName(*Name) && !(Root && McpResolvePropertyPath(Root, Name, Container, Path, Error))) {
      Own->SetField(Name, Pair.Value);
      Moved.Add(Name);
    }
  }
  for (const FString &Name : Moved) {
    (*Properties)->RemoveField(Name);
    Item->SetObjectField(TEXT("variables"), Own);
  }
}

bool McpSpawnOneDressed(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
                        const TSharedPtr<FMcpBridgeWebSocket> &Socket) {
  const auto Has = [&Payload](const TCHAR *Key) { return Payload->HasField(Key); };
  if (!Has(TEXT("variables")) && !Has(TEXT("properties")) && !Has(TEXT("materialPath")) && !Has(TEXT("attachTo"))) {
    return false;
  }
  const TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>(*Payload);
  Item->RemoveField(TEXT("action"));
  Item->RemoveField(TEXT("subAction"));
  const TSharedPtr<FJsonObject> Batch = MakeShared<FJsonObject>();
  Batch->SetStringField(TEXT("subAction"), TEXT("spawn_batch"));
  Batch->SetArrayField(TEXT("actors"), {MakeShared<FJsonValueObject>(Item)});
  const FString Id = RequestId + TEXT("#one");
  const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] { Bridge.RunHandlerInProcess(Id, TEXT("control_actor"), Batch, Socket); }, false);
  const TArray<TSharedPtr<FJsonValue>> *Rows = nullptr;
  if (!Reply.Result.IsValid() || !Reply.Result->TryGetArrayField(TEXT("results"), Rows) || Rows->Num() != 1) {
    Bridge.SendAutomationError(Socket, RequestId, Reply.Message, Reply.ErrorCode);
    return true;
  }
  const TSharedPtr<FJsonObject> Row = (*Rows)[0]->AsObject();
  if (!GetJsonBoolField(Row, TEXT("success"))) {
    Bridge.SendAutomationError(Socket, RequestId, GetJsonStringField(Row, TEXT("error")), GetJsonStringField(Row, TEXT("errorCode")));
    return true;
  }
  TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>(*Row);
  for (const TCHAR *Key : {TEXT("index"), TEXT("name"), TEXT("path")}) {
    Data->RemoveField(Key);
  }
  if (const TSharedPtr<FJsonValue> Undo = Reply.Result->TryGetField(TEXT("undo"))) {
    Data->SetField(TEXT("undo"), Undo);
  }
  const FString Path = GetJsonStringField(Row, TEXT("path")), Name = GetJsonStringField(Row, TEXT("name"), Path);
  if (AActor *Spawned = FindActorByNameInWorldForMcp(McpHandlerUtils::GetPlayOrEditorWorld(), Path, true)) {
    McpHandlerUtils::AddVerification(Data, Spawned);
  }
  // The actor stands; what did not go onto it is said, and the call has failed, as a batch says it of an item.
  TArray<FString> Missed;
  for (const TCHAR *Key : {TEXT("variablesError"), TEXT("propertiesError"), TEXT("materialError"), TEXT("attachError")}) {
    if (const FString Why = GetJsonStringField(Row, Key); !Why.IsEmpty()) {
      Missed.Add(Why);
    }
  }
  Bridge.SendAutomationResponse(Socket, RequestId, Missed.Num() == 0,
                                Missed.Num() == 0 ? FString(TEXT("Actor spawned"))
                                                  : FString::Printf(TEXT("%s stands, but not all it was to get was set: %s"), *Name, *FString::Join(Missed, TEXT("; "))),
                                Data, Missed.Num() == 0 ? FString() : FString(TEXT("SPAWN_INCOMPLETE")));
  return true;
}
