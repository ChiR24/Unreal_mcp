#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Property/McpPropActorAccess.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "Domains/Property/McpPropTarget.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Reflection/McpPropertyReflection.h"
#include "Foundation/BridgeHelpers/Security/McpSafeReflectionTarget.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropElements.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"

#include "GameFramework/Actor.h"

#include "Components/ActorComponent.h"
#include "Engine/Blueprint.h"

namespace {
// A batch read that read nothing answers with the code every item failed with: objects that are all missing are
// OBJECT_NOT_FOUND, not PROPERTY_NOT_FOUND. Items that failed for different reasons answer PROPERTY_BATCH_INCOMPLETE,
// as a write batch does, each naming its own. An item that failed without a code counts as PROPERTY_NOT_FOUND.
FString BatchFailureCode(const TArray<FString> &Codes) {
  const auto Of = [](const FString &Code) { return Code.IsEmpty() ? FString(TEXT("PROPERTY_NOT_FOUND")) : Code; };
  const FString First = Codes.Num() > 0 ? Of(Codes[0]) : Of(FString());
  for (const FString &Code : Codes) {
    if (Of(Code) != First) return TEXT("PROPERTY_BATCH_INCOMPLETE");
  }
  return First;
}
}

bool UEngineWireSubsystem::HandleGetObjectProperty(
    const FString &RequestId, const FString &Action,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  // objectPaths: the same read on several targets in one call, as set_property writes them (eight platforms' state
  // took eight calls, or a list filtered by a shared name). Each runs through this handler, propertyNames included.
  const TArray<TSharedPtr<FJsonValue>> *Paths = nullptr;
  if (Payload->TryGetArrayField(TEXT("objectPaths"), Paths) && Paths->Num() > 0) {
    TArray<TSharedPtr<FJsonValue>> Targets;
    TArray<FString> Codes;
    TMap<FString, FString> SaidFor; // a reason to the first target it was written out for
    int32 Read = 0;
    for (const TSharedPtr<FJsonValue> &Entry : *Paths) {
      FString Path;
      if (Entry.IsValid()) Entry->TryGetString(Path);
      Path.TrimStartAndEndInline();
      TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
      Row->SetStringField(TEXT("objectPath"), Path);
      // An object that is not there says so once, not once per property under propertyNames. A row that could not be
      // read carries its code beside the reason, so a missing object and a missing property tell apart without the text.
      if (!McpHandlerUtils::ResolveObjectFromPath(Path)) {
        Row->SetStringField(TEXT("error"), McpHandlerUtils::DescribeObjectNotFound(Path));
        Row->SetStringField(TEXT("errorCode"), Codes.Add_GetRef(TEXT("OBJECT_NOT_FOUND")));
        Targets.Add(MakeShared<FJsonValueObject>(Row));
        continue;
      }
      TSharedPtr<FJsonObject> One = MakeShared<FJsonObject>();
      One->Values = Payload->Values;
      for (const TCHAR *Field : {TEXT("objectPaths"), TEXT("actorName"), TEXT("name"), TEXT("blueprintPath")}) One->RemoveField(Field);
      One->SetStringField(TEXT("objectPath"), Path);
      const FString ItemId = FString::Printf(TEXT("%s#target%d"), *RequestId, Targets.Num());
      const FMcpCapturedResponse Reply = McpCaptureResponse(ItemId, [&] {
        HandleGetObjectProperty(ItemId, Action, One, RequestingSocket);
      });
      // propertyName rides along: the receipt redactor judges a value by that sibling name.
      for (const TCHAR *Field : {TEXT("propertyName"), TEXT("value"), TEXT("properties"), TEXT("missingProperties")}) {
        const TSharedPtr<FJsonValue> Value = Reply.Result.IsValid() ? Reply.Result->TryGetField(Field) : nullptr;
        if (Value.IsValid()) Row->SetField(Field, Value);
      }
      if (Reply.bSuccess) {
        ++Read;
      } else {
        // A reason several targets share (ten objects of one class that lack the property, each with the same three
        // lines) is written out for the first; the others name that target.
        const FString *Said = SaidFor.Find(Reply.Message);
        Row->SetStringField(TEXT("error"), Said ? FString::Printf(TEXT("The same as for %s."), **Said) : Reply.Message);
        if (!Said) SaidFor.Add(Reply.Message, Path);
        if (!Reply.ErrorCode.IsEmpty()) Row->SetStringField(TEXT("errorCode"), Reply.ErrorCode);
        Codes.Add(Reply.ErrorCode);
      }
      Targets.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
    Data->SetArrayField(TEXT("targets"), Targets);
    SendAutomationResponse(RequestingSocket, RequestId, Read > 0,
        FString::Printf(TEXT("Read %d of %d objects."), Read, Paths->Num()), Data,
        Read > 0 ? FString() : BatchFailureCode(Codes));
    return true;
  }

  // propertyNames: several reads of one target in one call, each through this handler under a captured id. A name that
  // does not resolve is listed under missingProperties with its reason; the others still answer.
  const TArray<TSharedPtr<FJsonValue>> *Names = nullptr;
  if (Payload->TryGetArrayField(TEXT("propertyNames"), Names) && Names->Num() > 0) {
    // The target is checked once, before its names: a missing or refused object answered PROPERTY_NOT_FOUND with its
    // own reason repeated under every name.
    FString First;
    for (const TSharedPtr<FJsonValue> &Name : *Names) {
      First = Name.IsValid() ? Name->AsString().TrimStartAndEnd() : FString();
      if (!First.IsEmpty()) break;
    }
    if (!First.IsEmpty()) {
      TSharedPtr<FJsonObject> Probe = MakeShared<FJsonObject>();
      Probe->Values = Payload->Values;
      Probe->SetStringField(TEXT("propertyName"), First);
      McpPropertyTarget::FPropertyTarget Checked;
      if (!McpPropertyTarget::ResolvePropertyTarget(*this, RequestId, Probe, RequestingSocket, Checked)) {
        return true;
      }
    }
    TArray<TSharedPtr<FJsonValue>> Rows, Missing;
    TArray<FString> Codes;
    for (const TSharedPtr<FJsonValue> &Name : *Names) {
      const FString Wanted = Name.IsValid() ? Name->AsString() : FString();
      TSharedPtr<FJsonObject> One = MakeShared<FJsonObject>();
      One->Values = Payload->Values;
      One->RemoveField(TEXT("propertyNames"));
      One->RemoveField(TEXT("propertyPath"));
      One->SetStringField(TEXT("propertyName"), Wanted);
      const FString ItemId = FString::Printf(TEXT("%s#read%d"), *RequestId, Rows.Num() + Missing.Num());
      const FMcpCapturedResponse Reply = McpCaptureResponse(ItemId, [&] {
        HandleGetObjectProperty(ItemId, Action, One, RequestingSocket);
      });
      const TSharedPtr<FJsonValue> Value = Reply.Result.IsValid() ? Reply.Result->TryGetField(TEXT("value")) : nullptr;
      FString Resolved;
      if (!Reply.bSuccess || !Value.IsValid() || !Reply.Result->TryGetStringField(TEXT("propertyName"), Resolved)) {
        Missing.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s: %s"), *Wanted, *Reply.Message)));
        Codes.Add(Reply.bSuccess ? FString() : Reply.ErrorCode);
        continue;
      }
      // The resolved name, never the caller's spelling: the receipt redactor judges a value by its sibling name.
      // A dotted path also comes back as asked under propertyPath (name-bearing for the redactor as well): reads
      // of IntroStage.Text and IntroRound.Text otherwise answered as two rows both named "Text".
      TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
      Row->SetStringField(TEXT("propertyName"), Resolved);
      if (!Wanted.Equals(Resolved, ESearchCase::CaseSensitive)) {
        Row->SetStringField(TEXT("propertyPath"), Wanted);
      }
      Row->SetField(TEXT("value"), Value);
      Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
    Data->SetArrayField(TEXT("properties"), Rows);
    if (Missing.Num() > 0) Data->SetArrayField(TEXT("missingProperties"), Missing);
    SendAutomationResponse(RequestingSocket, RequestId, Rows.Num() > 0,
        FString::Printf(TEXT("Read %d of %d properties.%s"), Rows.Num(), Names->Num(),
                        Rows.Num() > 0 ? TEXT("") : *(TEXT(" ") + Missing[0]->AsString())), Data, // a script hands on this sentence alone
        Rows.Num() > 0 ? FString() : BatchFailureCode(Codes));
    return true;
  }

  McpPropertyTarget::FPropertyTarget Target;
  if (!McpPropertyTarget::ResolvePropertyTarget(*this, RequestId, Payload, RequestingSocket, Target)) {
    return true;
  }
  UObject* RootObject = Target.RootObject;
  UBlueprint* ResolvedBlueprint = Target.Blueprint;
  const FString& PropertyName = Target.PropertyName;

  const bool bIsCDO = RootObject->HasAnyFlags(RF_ClassDefaultObject);
  AActor *Actor = Cast<AActor>(RootObject);
  if (Actor && McpPropertyActorAccess::IsActorTransformProperty(PropertyName)) {
    if (bIsCDO) {
      SendAutomationError(RequestingSocket, RequestId,
          TEXT("Cannot read runtime transform from a Blueprint CDO. Query the SCS template or a spawned instance instead."),
          TEXT("CDO_TRANSFORM"));
      return true;
    }
    const bool bLocation = PropertyName.Equals(TEXT("ActorLocation"), ESearchCase::IgnoreCase);
    const bool bRotation = PropertyName.Equals(TEXT("ActorRotation"), ESearchCase::IgnoreCase);
    TSharedPtr<FJsonObject> ResultPayload = McpHandlerUtils::CreateResultObject();
    ResultPayload->SetStringField(TEXT("propertyName"), PropertyName);
    McpHandlerUtils::AddVerification(ResultPayload, Actor);
    ResultPayload->SetObjectField(TEXT("value"),
        bRotation ? McpHandlerUtils::RotatorToJson(Actor->GetActorRotation())
                  : McpHandlerUtils::VectorToJson(bLocation ? Actor->GetActorLocation() : Actor->GetActorScale3D()));
    SendAutomationResponse(RequestingSocket, RequestId, true,
                           bLocation ? TEXT("Actor location retrieved.")
                           : bRotation ? TEXT("Actor rotation retrieved.") : TEXT("Actor scale retrieved."),
                           ResultPayload, FString());
    return true;
  }

  FString EffectivePropertyName = PropertyName;
  if (ResolvedBlueprint && PropertyName.Contains(TEXT(".")))
  {
      FString ComponentSegment, RemainingPath;
      PropertyName.Split(TEXT("."), &ComponentSegment, &RemainingPath);
      if (UActorComponent* CompTemplate = McpPropertyCdoComponents::FindCdoComponent(ResolvedBlueprint, RootObject, ComponentSegment, false))
      {
          RootObject = CompTemplate;
          EffectivePropertyName = RemainingPath;
      }
  }

  // The guard ran on the resolved root; the Blueprint component-template branch
  // above re-pointed RootObject, so the boundary is re-asserted on the target
  // the property will actually be read from. A template is rooted in a Blueprint
  // that already passed, but the fail-closed boundary must not depend on that
  // non-local invariant.
  if (!McpSafeReflectionTarget::IsAddressable(RootObject)) {
    SendAutomationError(RequestingSocket, RequestId,
                        McpSafeReflectionTarget::DenyMessage(),
                        McpSafeReflectionTarget::DenyCode());
    return true;
  }

  // An element path (Items[2].Damage, Profiles[Id=Axe].Damage, Map[key]) has its own walk, for get and set_property only.
  McpHandlerUtils::FPropertyResolveResult PropResult;
  FMcpElementPath Element;
  if (McpPathHasElements(EffectivePropertyName))
  {
      if (!McpResolveElementPath(RootObject, EffectivePropertyName, false, Element))
      {
          SendAutomationError(RequestingSocket, RequestId, Element.Error, Element.Code);
          return true;
      }
      PropResult.Property = Element.Property;
      PropResult.Container = Element.Container;
  }
  else
  {
      PropResult = McpHandlerUtils::ResolveProperty(RootObject, EffectivePropertyName);
  }
  if (!PropResult.IsValid())
  {
      SendAutomationError(RequestingSocket, RequestId, PropResult.Error, TEXT("PROPERTY_NOT_FOUND"));
      return true;
  }

  const TSharedPtr<FJsonValue> CurrentValue =
      McpPropertyReflection::ExportPropertyToJsonValue(PropResult.Container, PropResult.Property);
  if (!CurrentValue.IsValid()) {
    SendAutomationError(
        RequestingSocket, RequestId,
        FString::Printf(TEXT("Unable to export property %s."), *PropertyName),
        TEXT("PROPERTY_EXPORT_FAILED"));
    return true;
  }

  TSharedPtr<FJsonObject> ResultPayload = McpHandlerUtils::CreateResultObject();
  // Echo the RESOLVED property's canonical name, never the caller-supplied
  // string: UE property lookup is case-insensitive, and the sibling redactor
  // judges the echoed name with a case-sensitive classifier. Echoing the raw
  // caller string let `capabilitytoken` (lowercase, unsplittable) defeat sibling
  // masking while `CapabilityToken` was masked.
  ResultPayload->SetStringField(TEXT("propertyName"), PropResult.Property->GetName());
  ResultPayload->SetField(TEXT("value"), CurrentValue);

  McpHandlerUtils::AddVerification(ResultPayload, RootObject);

  SendAutomationResponse(RequestingSocket, RequestId, true,
                         TEXT("Property value retrieved."), ResultPayload,
                         FString());
  return true;
}
