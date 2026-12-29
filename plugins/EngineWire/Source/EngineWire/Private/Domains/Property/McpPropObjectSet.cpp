#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/AssetWorkflow/Materials/McpMaterialParent.h"
#include "Domains/Property/McpPropActorAccess.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "Domains/Property/McpPropCdoPropagation.h"
#include "Domains/Property/McpPropObjectWatch.h"
#include "Domains/Property/McpPropTarget.h"
#include "Domains/Property/McpPropWriteDiff.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/Reflection/McpPropertyReflection.h"
#include "Safety/McpSafeOperationsEnumUndo.h"
#include "Foundation/BridgeHelpers/Security/McpSafeReflectionTarget.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropElements.h"

#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"

#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Editor.h"
#include "Foundation/McpOwnTransaction.h"
#include "ScopedTransaction.h"

bool UEngineWireSubsystem::HandleSetObjectProperty(
    const FString &RequestId, const FString &Action,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  // properties (several values on one target) and objectPaths (the same write on several targets) run every write
  // through this handler again under a captured id, so each one keeps its own checks.
  McpPropertyTarget::FSetBatchReply Batch;
  if (McpPropertyTarget::RunSetBatch(RequestId, Payload, [&](const FString &ItemId, const TSharedPtr<FJsonObject> &One) {
        HandleSetObjectProperty(ItemId, Action, One, RequestingSocket); }, Batch)) {
    SendAutomationResponse(RequestingSocket, RequestId, Batch.bSuccess, Batch.Message, Batch.Data, Batch.ErrorCode);
    return true;
  }

  McpPropertyTarget::FPropertyTarget Target;
  if (!McpPropertyTarget::ResolvePropertyTarget(*this, RequestId, Payload, RequestingSocket, Target)) {
    return true;
  }
  UObject* RootObject = Target.RootObject;
  UBlueprint* ResolvedBlueprint = Target.Blueprint;
  FString ObjectPath = Target.ObjectPath;
  const FString& BlueprintPath = Target.BlueprintPath;
  const FString& PropertyName = Target.PropertyName;

  // What a Blueprint compile left behind is no target: a write there changes no default, is never saved, and used to
  // answer success.
  if (McpPropertyTarget::IsSupersededTarget(RootObject)) {
    SendAutomationError(RequestingSocket, RequestId,
        FString::Printf(TEXT("'%s' (class %s) is an object a Blueprint compile left behind: nothing reads it and nothing "
                             "saves it, so a write there changes no default. Address the Blueprint itself with "
                             "blueprintPath (its current default object), or the live actor or asset."),
                        *ObjectPath, *RootObject->GetClass()->GetName()),
        TEXT("STALE_TARGET"));
    return true;
  }

  const TSharedPtr<FJsonValue> ValueField = Payload->TryGetField(TEXT("value"));
  if (!ValueField.IsValid()) {
      SendAutomationError(RequestingSocket, RequestId, TEXT("set_object_property payload missing value field."), TEXT("INVALID_VALUE"));
      return true;
  }

  // A watch is resolved before anything is written, so a bad one leaves the target untouched.
  McpPropertyWatch::FWatch Watch;
  bool bWatch = false;
  if (!McpPropertyWatch::ParseWatch(*this, RequestId, Payload, RequestingSocket, RootObject, Watch, bWatch)) return true;

  const bool bIsClassDefaultObject = RootObject->HasAnyFlags(RF_ClassDefaultObject);
  if (AActor *Actor = Cast<AActor>(RootObject))
  {
      if (bWatch && (McpPropertyActorAccess::IsActorTransformProperty(PropertyName) ||
                     PropertyName.Equals(TEXT("bHidden"), ESearchCase::IgnoreCase)))
      {
          SendAutomationError(RequestingSocket, RequestId,
              TEXT("watch samples after a reflected property write; an actor's transform and bHidden are set directly "
                   "(control_actor.get_transform readMode motion samples an actor over time)."),
              TEXT("INVALID_ARGUMENT"));
          return true;
      }
      if (McpPropertyActorAccess::TryHandleSetActorProperty(
              *this, RequestId, PropertyName, Payload, ValueField, Actor,
              bIsClassDefaultObject, RequestingSocket))
      {
          return true;
      }
  }

  FString EffectivePropertyName = PropertyName;
  McpPropertyCdoComponents::FCreatedInheritedOverride CreatedOverride;
  bool bFoundCdoComponent = false;

  if (ResolvedBlueprint && PropertyName.Contains(TEXT(".")))
  {
      FString ComponentSegment, RemainingPath;
      PropertyName.Split(TEXT("."), &ComponentSegment, &RemainingPath);
      if (UActorComponent* CompTemplate = McpPropertyCdoComponents::FindCdoComponent(
          ResolvedBlueprint, RootObject, ComponentSegment, true,
          &CreatedOverride,
          &bFoundCdoComponent))
      {
          RootObject = CompTemplate;
          EffectivePropertyName = RemainingPath;
          ObjectPath = CompTemplate->GetPathName();
      }
      else if (bFoundCdoComponent)
      {
          SendAutomationError(RequestingSocket, RequestId,
              FString::Printf(TEXT("Unable to create inherited component override for '%s' on Blueprint '%s'."), *ComponentSegment, *BlueprintPath),
              TEXT("COMPONENT_OVERRIDE_FAILED"));
          return true;
      }
  }

  // The guard ran on the resolved root; the Blueprint component-template branch
  // above re-pointed RootObject, so the boundary is re-asserted on the target
  // that Modify()/ApplyJsonValueToProperty()/PostEditChange() will actually hit.
  // A template is rooted in a Blueprint that already passed, but the fail-closed
  // boundary must not depend on that non-local invariant.
  if (!McpSafeReflectionTarget::IsAddressable(RootObject)) {
    SendAutomationError(RequestingSocket, RequestId, McpSafeReflectionTarget::DenyMessage(), McpSafeReflectionTarget::DenyCode());
    return true;
  }

  // The shared resolver get_property and the component actions use: dotted
  // paths at any depth, and a bare name that lives in one struct member.
  void* TargetContainer = nullptr;
  FString ResolveError, ResolvedPath;
  // An element path (Items[2].Damage, Profiles[Id=Axe].Damage, Map[key]) has its own walk, for get and set_property only.
  FMcpElementPath Element;
  const bool bElement = McpPathHasElements(EffectivePropertyName);
  if (bElement && !McpResolveElementPath(RootObject, EffectivePropertyName, true, Element)) {
      CreatedOverride.Rollback();
      SendAutomationError(RequestingSocket, RequestId, Element.Error, Element.Code);
      return true;
  }
  ResolvedPath = EffectivePropertyName;
  TargetContainer = Element.Container;
  FProperty* Property = bElement ? Element.Property
      : McpPropertyTarget::ResolveForWrite(RootObject, EffectivePropertyName, TargetContainer, ResolvedPath, ResolveError);
  if (!Property || !TargetContainer) {
      CreatedOverride.Rollback();
      if (EffectivePropertyName.Contains(TEXT("."))) {
          SendAutomationError(RequestingSocket, RequestId,
              FString::Printf(TEXT("Failed to resolve nested property path '%s': %s"), *PropertyName, *ResolveError),
              TEXT("PROPERTY_NOT_FOUND"));
          return true;
      }
      // Name the object that was ACTUALLY resolved, not just the path the
      // caller sent. When a sub-object path (…:PersistentLevel.Foo) fails to
      // resolve, resolution falls back to an outer object and this error
      // then blamed the property — sending callers to hunt for a property
      // that exists, on an object they never addressed. Showing both makes
      // the real fault (the path didn't resolve to what you meant) visible.
      const FString ResolvedPathName = RootObject->GetPathName();
      const FString Detail =
          ResolvedPathName.Equals(ObjectPath)
              ? FString::Printf(TEXT("Property '%s' not found on object '%s' (%s)."),
                                *PropertyName, *ObjectPath, *ResolveError)
              : FString::Printf(
                    TEXT("Property '%s' not found. Requested object '%s' did not "
                         "resolve; the request was applied to '%s' (class '%s') "
                         "instead. For a sub-object such as an actor in a level, "
                         "address it with actorName rather than objectPath."),
                    *PropertyName, *ObjectPath, *ResolvedPathName,
                    *RootObject->GetClass()->GetName());
      SendAutomationError(RequestingSocket, RequestId, Detail,
          TEXT("PROPERTY_NOT_FOUND"));
      return true;
  }

  // What holds the value: the root, or the part of an actor (another object) the path leads into. It is recorded for undo, told and
  // drawn anew itself. An actor does that for its root part alone and in a running game for none: a fog there went on as it was.
  if (!bElement && !(McpResolveElementPath(RootObject, ResolvedPath, true, Element) && Element.Property == Property)) Element.Owner = RootObject;
  const bool bPart = Element.Owner != RootObject;

  // The placed copies that never overrode this default follow it, as the details panel makes them.
  const TArray<UObject*> Followers = McpPropertyCdoPropagation::CollectFollowers(RootObject, ResolvedPath);
  if (McpPropertyCdoComponents::ReachesOutsideCaller(Followers)) {
      CreatedOverride.Rollback();
      SendAutomationError(RequestingSocket, RequestId, McpPropertyCdoComponents::OutsideCopiesRefusal, McpAuthorizationCodes::PathNotPermitted);
      return true;
  }
  // An instanced object exports under a new name in every copy, so it never reads back as written.
  const bool bCompare = !Property->HasAnyPropertyFlags(CPF_InstancedReference | CPF_ContainsInstancedReference);
  const FString BeforeText = bCompare ? McpPropertyTarget::ValueText(Property, TargetContainer) : FString();
  // The value the write replaces, for the reply's diff (McpPropertyDiff::AddWriteDiff).
  const TSharedPtr<FJsonValue> BeforeValue = bCompare ? McpPropertyReflection::ExportWrittenValueToJson(TargetContainer, Property) : nullptr;
  // Modify() marks the package dirty unless told not to: markDirty false left a level unsaved all the same.
  const bool bMarkDirty = GetJsonBoolField(Payload, TEXT("markDirty"), true);
  // Modify used to run with no transaction open, so undo never took a write back. One step holds the write and what it
  // sets off (copies following a default, the owners' refresh) and closes before a Blueprint compile below; an object
  // undo cannot record (a running game's) leaves no step, which the reply's undo block then says. A widget of the game is made
  // with the flag that has undo record it, and is let go of here.
  for (UObject* Each : {RootObject, Element.Owner}) if (McpHandlerUtils::IsOfRunningGame(Each)) Each->ClearFlags(RF_Transactional);
  TOptional<FMcpOwnTransaction> Transaction;
  Transaction.Emplace(FText::FromString(TEXT("Set Property")));
  // An enum goes into the step as a change undo can apply: restoring its saved state crashes the editor from UE 5.7.
  // Declared after the transaction, so a return closes it first, while the step is still open.
  TOptional<McpSafeOperations::FMcpEnumUndo> EnumUndo;
  if (UEnum* Enum = Cast<UEnum>(RootObject))
  {
      EnumUndo.Emplace(Enum);
  }
  UMaterialInterface* const ParentBefore = McpMaterialParent::HeldParent(RootObject);
  // A Blueprint's default object carries no transactional flag, so Modify recorded nothing: undo took back the call before.
  // Undo finds it by name, so the one the compile below makes in its place takes the value back.
  if (bIsClassDefaultObject && ResolvedBlueprint) RootObject->SetFlags(RF_Transactional);
  RootObject->Modify(bMarkDirty);
  if (bPart) Element.Owner->Modify(bMarkDirty);

  FString ConversionError;
  if (!McpPropertyTarget::WriteValue(RootObject, EffectivePropertyName, Property, TargetContainer, ValueField, ConversionError, Element.Owner))
  {
      CreatedOverride.Rollback();
      SendAutomationError(RequestingSocket, RequestId, ConversionError, TEXT("PROPERTY_CONVERSION_FAILED"));
      // A refused value leaves nothing of itself (ApplyJsonValueToProperty); the step is undone for what was made for it.
      EnumUndo.Reset();
      Transaction->Undo(); // only a step this write recorded: in Play there is none, and the newest is the user's
      return true;
  }
  // A material instance takes a written parent as its editor gives one (its own shaders compiled for it), or keeps its own.
  if (!McpMaterialParent::ApplyWrittenParent(RootObject, ResolvedPath, ParentBefore, ConversionError))
  {
      SendAutomationError(RequestingSocket, RequestId, ConversionError, TEXT("INVALID_PARENT"));
      // The refused parent was put back: the step goes too.
      Transaction->Drop();
      return true;
  }
  const int32 FollowersUpdated = McpPropertyCdoPropagation::ApplyToFollowers(Followers, ResolvedPath, ValueField);

  // A Blueprint's default object is replaced by every compile, and a variable the Blueprint declares gets its value
  // back from the text of its default: the write above alone was gone after the compile below, while the reply read
  // the value off the replaced copy and said success. Any other object can put a value back in its own change handling.
  const bool bDefaultObject = ResolvedBlueprint && RootObject->HasAnyFlags(RF_ClassDefaultObject);
  if (bDefaultObject)
  {
      McpPropertyTarget::KeepDeclaredDefault(ResolvedBlueprint, RootObject, ResolvedPath);
  }
  const FString WrittenText = bCompare ? McpPropertyTarget::ValueText(Property, TargetContainer) : FString();

  if (bMarkDirty) RootObject->MarkPackageDirty();

  bool bCompiledBlueprint = false;
  // The details panel names the property it changed; PostEditChange() named none, so an object that works one value
  // out from another there (a Niagara system's warm-up tick count from its warm-up time) kept the old one. Both name
  // the whole chain, member to leaf, as the details panel does.
  if (bElement || bPart) McpNotifyElementWrite(Element);
  if (bPart) McpRefreshComponentAfterEdit(Cast<UActorComponent>(Element.Owner));
  if (!bElement) McpNotifyPathWrite(RootObject, ResolvedPath, Property);
  McpRefreshComponentAfterEdit(Cast<UActorComponent>(RootObject));
  McpPropertyTarget::NotifyOwners(RootObject);
  McpPropertyActorAccess::RefreshNodeAfterEdit(Element.Owner);
  EnumUndo.Reset();
  Transaction.Reset();
  // A value the object's own change handling put back was never applied (a StaticMeshActor's mesh restored a raw
  // CollisionEnabled from its mesh's default collision), and the reply read the old value back while it said success.
  // One it only adjusted (a clamp, a warm-up time snapped to whole ticks) is applied, and the message names it.
  const FString AfterText = bCompare && !bDefaultObject ? McpPropertyTarget::ValueText(Property, TargetContainer) : WrittenText;
  const bool bAdjusted = AfterText != WrittenText;
  if (bAdjusted && AfterText == BeforeText)
  {
      CreatedOverride.Rollback();
      SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("'%s' reads '%s' again after the object's own "
          "change handling ran, not the '%s' written: the object works it out from another of its settings, so change that "
          "one instead."), *Property->GetName(), *AfterText, *WrittenText), TEXT("PROPERTY_SET_FAILED"));
      return true;
  }
  if (ResolvedBlueprint)
  {
      FBlueprintEditorUtils::MarkBlueprintAsModified(ResolvedBlueprint);
      // Marking alone leaves the previously generated class defaults in place,
      // so a value written to the CDO does not reach instances spawned from the
      // class until something else recompiles. Compile here so the write means
      // what the caller asked for.
      // A variable the Blueprint declares is a property of the class the compile replaces and frees: its name is read
      // first, and the property is found again on the new class below (reading it after the compile crashed the editor).
      const FString PropertyLabel = Property->GetName();
      McpCompileBlueprint(ResolvedBlueprint, nullptr, EBlueprintCompileOptions::None);
      bCompiledBlueprint = true;
      if (bDefaultObject)
      {
          // Read the write back off the new default object: it is what a spawn gets, what the reply describes and
          // what gets saved. A value the compile did not keep is an error, never a success.
          UObject* Replaced = RootObject;
          FString KeptText;
          const bool bFound = McpPropertyTarget::FindOnCurrentDefault(ResolvedBlueprint, ResolvedPath, RootObject, Property, TargetContainer);
          if (bFound)
          {
              MCP_PROPERTY_EXPORT_TEXT(Property, KeptText, Property->ContainerPtrToValuePtr<void>(TargetContainer), nullptr, nullptr, PPF_None);
              if (bWatch && Watch.Object.Get() == Replaced)
              {
                  Watch.Object = RootObject;
              }
          }
          if (!bFound || (bCompare && KeptText != WrittenText))
          {
              SendAutomationError(RequestingSocket, RequestId,
                  FString::Printf(TEXT("The Blueprint compile did not keep the write: '%s' reads '%s' on the Blueprint's default "
                                       "object afterwards, not '%s'."),
                                  *PropertyLabel, bFound ? *KeptText : TEXT("(property gone)"), *WrittenText),
                  TEXT("PROPERTY_SET_FAILED"));
              return true;
          }
      }
      else if (RootObject->HasAnyFlags(RF_DefaultSubObject))
      {
          // A native component of the class defaults was replaced along with them: the reply describes its successor.
          McpPropertyTarget::FindOnCurrentDefault(ResolvedBlueprint, ResolvedPath, RootObject, Property, TargetContainer, RootObject->GetFName());
      }
  }
  const bool bMaterialRebuilt = McpPropertyActorAccess::RefreshMaterialHostAfterEdit(RootObject);
  McpPropertyActorAccess::RefreshNiagaraHostAfterEdit(RootObject);

  FString SaveSkippedReason;
  const bool bSaved = McpPropertyTarget::SaveAfterWrite(bPart ? Element.Owner : RootObject, ResolvedBlueprint, bMarkDirty, SaveSkippedReason);

  TSharedPtr<FJsonObject> ResultPayload = McpHandlerUtils::CreateResultObject();
  // Echo the RESOLVED property's canonical name, never the caller-supplied
  // string: UE property lookup is case-insensitive, and the sibling redactor
  // judges the echoed name with a case-sensitive classifier.
  ResultPayload->SetStringField(TEXT("propertyName"), Property->GetName());
  ResultPayload->SetBoolField(TEXT("saved"), bSaved);
  if (!SaveSkippedReason.IsEmpty()) {
      ResultPayload->SetStringField(TEXT("saveSkippedReason"), SaveSkippedReason);
  }
  // A Blueprint write only reaches future instances once the class is rebuilt,
  // so say whether that happened rather than leaving the caller to assume it.
  ResultPayload->SetBoolField(TEXT("blueprintCompiled"), bCompiledBlueprint);
  if (Followers.Num() > 0) ResultPayload->SetNumberField(TEXT("instancesUpdated"), FollowersUpdated);
  // A material expression's write reaches material instances only once its material has rebuilt its parameter
  // lists, so say that happened (a renamed ParameterName was invisible to instances until something else did).
  if (bMaterialRebuilt) {
      ResultPayload->SetBoolField(TEXT("materialRebuilt"), true);
  }
  McpHandlerUtils::AddVerification(ResultPayload, RootObject);

  if (TSharedPtr<FJsonValue> CurrentValue = McpPropertyReflection::ExportWrittenValueToJson(TargetContainer, Property))
  {
      ResultPayload->SetField(TEXT("value"), CurrentValue);
  }
  // AfterText is what the object holds now; on a Blueprint default the compile kept WrittenText, checked above. An
  // instanced object reads back under a new name every time, so it has no diff.
  if (bCompare) McpPropertyDiff::AddWriteDiff(*ResultPayload, BeforeValue, AfterText != BeforeText);

  if (bWatch) {
      McpPropertyWatch::SendAfterWatch(*this, RequestId, RequestingSocket, ResultPayload, Watch);
      return true;
  }
  SendAutomationResponse(RequestingSocket, RequestId, true, bAdjusted ? FString::Printf(TEXT("Property value updated; the "
      "object's own change handling made it '%s'."), *AfterText) : FString(TEXT("Property value updated.")), ResultPayload);
  return true;
}
