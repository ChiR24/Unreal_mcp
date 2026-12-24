#include "Domains/Property/McpPropTarget.h"

#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpOwnTransaction.h"

namespace McpPropertyTarget
{
namespace
{
FMcpCapturedResponse RunCaptured(const FString& ItemId, const TSharedPtr<FJsonObject>& One, FSetBatchWrite RunOne)
{
  return McpCaptureResponse(ItemId, [&] { RunOne(ItemId, One); });
}

// A write that was refused: the target or property it was for, and why.
using FRefusal = TPair<FString, FString>;

// A reason without the object paths it quotes ('/Game/Map.Map:PersistentLevel.Light_3'): a refusal names the object it
// was for, so two targets refused for the same reason differ in that path and in nothing else.
FString WithoutPaths(const FString& Reason)
{
  FString Out;
  int32 Copied = 0;
  for (;;) {
    const int32 At = Reason.Find(TEXT("'/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Copied);
    const int32 Close = At == INDEX_NONE ? INDEX_NONE : Reason.Find(TEXT("'"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1);
    if (Close == INDEX_NONE) break;
    Out += Reason.Mid(Copied, At - Copied) + TEXT("''");
    Copied = Close + 1;
  }
  return Out + Reason.Mid(Copied);
}

// "<name>: <why>" for each refusal. A reason several share (ten objects of one class that lack the property, each
// answered with the same three lines) is said once, for the first of them, with the others named after it.
FString Reasons(const TArray<FRefusal>& Failed)
{
  TArray<FString> Lines, Said;
  for (const FRefusal& One : Failed) {
    const FString Shared = WithoutPaths(One.Value);
    if (Said.Contains(Shared)) continue;
    Said.Add(Shared);
    TArray<FString> Others;
    for (const FRefusal& Other : Failed) {
      if (&Other != &One && WithoutPaths(Other.Value) == Shared) Others.Add(Other.Key);
    }
    Lines.Add(One.Key + TEXT(": ") + One.Value +
              (Others.Num() > 0 ? FString::Printf(TEXT(" (the same for %s)"), *FString::Join(Others, TEXT(", "))) : FString()));
  }
  return FString::Join(Lines, TEXT("; "));
}

void Finish(FSetBatchReply& Out, const TSharedPtr<FJsonObject>& Data, const TCHAR* RowsField,
            const TArray<TSharedPtr<FJsonValue>>& Rows, const TArray<FRefusal>& Failed, const FString& Done)
{
  Data->SetArrayField(RowsField, Rows);
  Data->SetNumberField(TEXT("applied"), Rows.Num() - Failed.Num());
  Out.Data = Data;
  Out.bSuccess = Failed.Num() == 0;
  Out.Message = Out.bSuccess ? Done : Reasons(Failed);
  Out.ErrorCode = Out.bSuccess ? FString() : FString(TEXT("PROPERTY_BATCH_INCOMPLETE"));
}

// properties: several values on one target in one call ({BoxExtent, CollisionProfileName}).
void RunProperties(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, const FJsonObject& Properties,
                   FSetBatchWrite RunOne, FSetBatchReply& Out)
{
  TArray<TSharedPtr<FJsonValue>> Rows;
  TArray<FRefusal> Failed;
  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  double InstancesUpdated = -1.0;
  for (const auto& Pair : Properties.Values) {
    const FString PairKey(*Pair.Key);
    TSharedPtr<FJsonObject> One = MakeShared<FJsonObject>();
    One->Values = Payload->Values;
    for (const TCHAR *Field : {TEXT("properties"), TEXT("propertyPath"), TEXT("watch")}) One->RemoveField(Field);
    One->SetStringField(TEXT("propertyName"), PairKey);
    One->SetField(TEXT("value"), Pair.Value);
    const FMcpCapturedResponse Reply = RunCaptured(FString::Printf(TEXT("%s#prop%d"), *RequestId, Rows.Num()), One, RunOne);
    TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
    Row->SetStringField(TEXT("propertyName"), PairKey);
    Row->SetBoolField(TEXT("applied"), Reply.bSuccess);
    if (!Reply.bSuccess) Failed.Emplace(PairKey, Reply.Message);
    // assetPath names the Blueprint or material a class-default or expression write saved: without it a batch on
    // a Blueprint's class defaults recompiled and saved the Blueprint while its receipt listed no change. Every row
    // saves the same package, so the last row's saved/saveSkippedReason is what reached disk.
    // The row is the write's diff: the value it left, and the one it replaced (before) or unchanged.
    for (const TCHAR *Field : {TEXT("value"), TEXT("before"), TEXT("unchanged"), TEXT("actorName"), TEXT("actorPath"),
                               TEXT("packagePath"), TEXT("blueprintCompiled"), TEXT("assetPath"), TEXT("materialRebuilt"),
                               TEXT("saved"), TEXT("saveSkippedReason")}) {
      const TSharedPtr<FJsonValue> Value = Reply.Result.IsValid() ? Reply.Result->TryGetField(Field) : nullptr;
      const bool bRowField = FCString::Strcmp(Field, TEXT("value")) == 0 || FCString::Strcmp(Field, TEXT("before")) == 0 ||
                             FCString::Strcmp(Field, TEXT("unchanged")) == 0;
      if (Value.IsValid()) (bRowField ? Row : Data)->SetField(Field, Value);
    }
    double Updated = 0.0;
    // The same placed copies follow every write of the batch, so the count is the most any one write moved, not a sum.
    if (Reply.Result.IsValid() && Reply.Result->TryGetNumberField(TEXT("instancesUpdated"), Updated)) InstancesUpdated = FMath::Max(InstancesUpdated, Updated);
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  if (InstancesUpdated >= 0.0) Data->SetNumberField(TEXT("instancesUpdated"), InstancesUpdated);
  Finish(Out, Data, TEXT("properties"), Rows, Failed, FString::Printf(TEXT("Set %d properties."), Rows.Num()));
}

// objectPaths: the same write on several targets (eight ambient sounds' VolumeMultiplier took eight calls). Each entry
// is the whole target of its write, so actorName and the other target fields are dropped; with properties, every
// target runs that batch. changedEntities names what the writes changed (the actor, else the package), which the
// receipt lists as changes.
void RunTargets(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, const TArray<TSharedPtr<FJsonValue>>& Paths,
                FSetBatchWrite RunOne, FSetBatchReply& Out)
{
  TArray<TSharedPtr<FJsonValue>> Rows;
  TArray<FRefusal> Failed;
  TArray<FString> Changed;
  for (const TSharedPtr<FJsonValue>& Entry : Paths) {
    FString Path;
    if (Entry.IsValid()) Entry->TryGetString(Path);
    Path.TrimStartAndEndInline();
    TSharedPtr<FJsonObject> One = MakeShared<FJsonObject>();
    One->Values = Payload->Values;
    for (const TCHAR *Field : {TEXT("objectPaths"), TEXT("actorName"), TEXT("name"), TEXT("blueprintPath"), TEXT("watch")}) One->RemoveField(Field);
    One->SetStringField(TEXT("objectPath"), Path);
    const FMcpCapturedResponse Reply = RunCaptured(FString::Printf(TEXT("%s#target%d"), *RequestId, Rows.Num()), One, RunOne);
    TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
    Row->SetStringField(TEXT("objectPath"), Path);
    Row->SetBoolField(TEXT("applied"), Reply.bSuccess);
    if (!Reply.bSuccess) Failed.Emplace(Path, Reply.Message);
    FString Entity;
    if (Reply.bSuccess && Reply.Result.IsValid() && (Reply.Result->TryGetStringField(TEXT("actorPath"), Entity) || Reply.Result->TryGetStringField(TEXT("assetPath"), Entity))) Changed.AddUnique(Entity);
    for (const TCHAR *Field : {TEXT("value"), TEXT("before"), TEXT("unchanged"), TEXT("properties"), TEXT("actorPath"),
                               TEXT("instancesUpdated"), TEXT("saved"), TEXT("saveSkippedReason")}) {
      const TSharedPtr<FJsonValue> Value = Reply.Result.IsValid() ? Reply.Result->TryGetField(Field) : nullptr;
      if (Value.IsValid()) Row->SetField(Field, Value);
    }
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  TArray<TSharedPtr<FJsonValue>> ChangedValues = McpHandlerUtils::ToJsonStringArray(Changed);
  Data->SetArrayField(TEXT("changedEntities"), ChangedValues);
  Finish(Out, Data, TEXT("targets"), Rows, Failed, FString::Printf(TEXT("Wrote %d objects."), Rows.Num()));
}
}

bool RunSetBatch(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FSetBatchWrite RunOne, FSetBatchReply& Out)
{
  if (!Payload.IsValid()) return false;
  const TArray<TSharedPtr<FJsonValue>>* Paths = nullptr;
  const TSharedPtr<FJsonObject>* Properties = nullptr;
  const bool bTargets = Payload->TryGetArrayField(TEXT("objectPaths"), Paths) && Paths->Num() > 0;
  if (!bTargets && !(Payload->TryGetObjectField(TEXT("properties"), Properties) && (*Properties)->Values.Num() > 0)) return false;
  // One undo step for all of them: three values on an actor left three. Handed over, since a Blueprint compiled or an asset
  // saved among them must not run inside an open step: it ends there and the next one begins.
  const FMcpOwnTransaction::FHandOver Step(FText::FromString(TEXT("Set Property")), [] {});
  if (bTargets) RunTargets(RequestId, Payload, *Paths, RunOne, Out);
  else RunProperties(RequestId, Payload, **Properties, RunOne, Out);
  return true;
}
}
