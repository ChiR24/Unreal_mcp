#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/Property/McpPropTarget.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropPath.h"
#include "Foundation/BridgeHelpers/Properties/McpPropApply.h"
#include "Foundation/Reflection/McpPropertyReflection.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/BridgeHelpers/Properties/McpPropKeptValue.h"

#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UnrealType.h"

namespace McpBlueprintHandlers {
bool HandleBlueprintSetDefaultLiteral(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  if (ActionMatchesPattern(TEXT("set_default"))) {
    FString Path = RequireBlueprintPath(Context, TEXT("blueprint_set_default"));
    if (Path.IsEmpty()) {
      return true;
    }

    // variableName and defaultValue are what the family's other edits call a variable and its default. A client that
    // fills every field sends the name it does not use empty (or null): the other one is the one meant.
    FString PropertyName;
    if (!LocalPayload->TryGetStringField(TEXT("propertyName"), PropertyName) || PropertyName.TrimStartAndEnd().IsEmpty()) {
      LocalPayload->TryGetStringField(TEXT("variableName"), PropertyName);
    }
    if (PropertyName.TrimStartAndEnd().IsEmpty()) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("propertyName (or variableName) required"),
                             TEXT("INVALID_ARGUMENT"));
      return true;
    }

    TSharedPtr<FJsonValue> ValueField =
        LocalPayload->TryGetField(TEXT("propertyValue"));
    const TSharedPtr<FJsonValue> DefaultValue = LocalPayload->TryGetField(TEXT("defaultValue"));
    ValueField = ValueField.IsValid() && !(ValueField->IsNull() && DefaultValue.IsValid()) ? ValueField : DefaultValue;
    if (!ValueField.IsValid()) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("propertyValue (or defaultValue) required"),
                             TEXT("INVALID_ARGUMENT"));
      return true;
    }

    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("HandleBlueprintAction: blueprint_set_default start "
                "RequestId=%s Path=%s Prop=%s"),
           *RequestId, *Path, *PropertyName);

    FString LocalNormalized;
    FString LocalLoadError;
    UBlueprint *Blueprint =
        LoadBlueprintAsset(Path, LocalNormalized, LocalLoadError);
    if (!Blueprint) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             LocalLoadError.IsEmpty()
                                 ? TEXT("Failed to load blueprint")
                                 : LocalLoadError,
                             TEXT("BLUEPRINT_NOT_FOUND"));
      return true;
    }

    if (!Blueprint->GeneratedClass) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("Blueprint has no generated class"),
                             TEXT("INVALID_BLUEPRINT"));
      return true;
    }

    UObject *CDO = Blueprint->GeneratedClass->GetDefaultObject();
    if (!CDO) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("Could not get CDO"),
                             TEXT("INVALID_BLUEPRINT"));
      return true;
    }

    void *TargetContainer = nullptr;
    FProperty *Property = nullptr;
    FString ResolveError;

    if (PropertyName.Contains(TEXT("."))) {
      Property = ResolveNestedPropertyPath(CDO, PropertyName, TargetContainer,
                                           ResolveError);
    } else {
      TargetContainer = CDO;
      Property = CDO->GetClass()->FindPropertyByName(*PropertyName);
      if (!Property) {
        ResolveError =
            FString::Printf(TEXT("Property '%s' not found"), *PropertyName);
      }
    }

    if (!Property || !TargetContainer) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             ResolveError.IsEmpty() ? TEXT("Property not found")
                                                    : ResolveError,
                             TEXT("PROPERTY_NOT_FOUND"));
      return true;
    }

    // A placed instance still holding the old default takes the new one, as the Details panel
    // propagates a class default; a compile that keeps the class layout does not reinstance, so
    // without this every placed actor kept the old value under a success reply. They are found before
    // anything changes: a caller held to paths is refused when one lies outside them.
    TOptional<FMcpKeptValue> Old; // let go before the compile below, which frees a declared variable's property
    Old.Emplace(*Property, TargetContainer);
    TArray<UObject *> Instances, Followers;
    TArray<void *> FollowerContainers;
    CDO->GetArchetypeInstances(Instances);
    for (UObject *Instance : Instances) {
      void *InstanceContainer = Instance;
      FString Unused;
      if (IsValid(Instance) && !Instance->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) &&
          (!PropertyName.Contains(TEXT(".")) ||
           ResolveNestedPropertyPath(Instance, PropertyName, InstanceContainer, Unused) == Property) &&
          InstanceContainer && Old->Is(Property->ContainerPtrToValuePtr<void>(InstanceContainer))) {
        Followers.Emplace(Instance);
        FollowerContainers.Emplace(InstanceContainer);
      }
    }
    if (McpPropertyCdoComponents::ReachesOutsideCaller(Followers)) {
      Bridge.SendAutomationError(RequestingSocket, RequestId, McpPropertyCdoComponents::OutsidePlacedCopiesRefusal,
                                 McpAuthorizationCodes::PathNotPermitted);
      return true;
    }

    Blueprint->Modify();
    CDO->Modify();
    FString ConversionError;
    const bool bApplied = ApplyJsonValueToProperty(TargetContainer, Property, ValueField, ConversionError);
    int32 InstancesUpdated = 0;
    for (int32 Index = 0; bApplied && Index < Followers.Num(); ++Index) {
      UObject *Instance = Followers[Index];
      Instance->Modify();
      Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(FollowerContainers[Index]),
                                  Property->ContainerPtrToValuePtr<void>(TargetContainer));
      Instance->PostEditChange();
      // Preview copies (the Blueprint editor's viewport, placement checks) take the value too, but only
      // actors placed in a level count: a class with no placed copies answered 2.
      const UWorld *World = Instance->GetWorld();
      if (World && (World->WorldType == EWorldType::Editor || World->WorldType == EWorldType::PIE ||
                    World->WorldType == EWorldType::Game)) {
        ++InstancesUpdated;
      }
    }
    if (!bApplied) {
      Old->PutBack(); // a struct stops at the member it cannot take, the ones before it written
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             ConversionError,
                             TEXT("CONVERSION_FAILED"));
      return true;
    }

    Old.Reset();
    // Captured before the compile frees a property the Blueprint declares. An instanced object exports under a new name
    // in every copy, so it never reads back as written and is not compared.
    const FString WrittenText = McpPropertyTarget::ValueText(Property, TargetContainer);
    const bool bCompare = !Property->HasAnyPropertyFlags(CPF_InstancedReference | CPF_ContainsInstancedReference);
    // A variable the Blueprint declares takes its default back from the declaration on every compile, so the written
    // value goes there too: the compile below put the old value back while the reply showed the new one.
    McpPropertyTarget::KeepDeclaredDefault(Blueprint, CDO, PropertyName);
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    McpSafeCompileBlueprint(Blueprint);
    // Read back off the new default object (what a spawn gets): a value the compile did not keep is an error.
    UObject *Fresh = nullptr;
    FProperty *Kept = nullptr;
    void *KeptContainer = nullptr;
    const bool bFound = McpPropertyTarget::FindOnCurrentDefault(Blueprint, PropertyName, Fresh, Kept, KeptContainer);
    const FString KeptText = bFound ? McpPropertyTarget::ValueText(Kept, KeptContainer) : FString(TEXT("(property gone)"));
    if (!bFound || (bCompare && KeptText != WrittenText)) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
          FString::Printf(TEXT("The Blueprint compile did not keep the write: '%s' reads '%s' on the Blueprint's default "
                               "object afterwards, not '%s'."), *PropertyName, *KeptText, *WrittenText),
          TEXT("PROPERTY_SET_FAILED"));
      return true;
    }
    const TSharedPtr<FJsonValue> CurrentValue = McpPropertyReflection::ExportPropertyToJsonValue(KeptContainer, Kept);
    const bool bSaved = SaveLoadedAssetThrottled(Blueprint);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("propertyName"), PropertyName);
    Result->SetStringField(TEXT("blueprintPath"), LocalNormalized);
    Result->SetNumberField(TEXT("instancesUpdated"), InstancesUpdated);

    if (CurrentValue.IsValid()) {
      Result->SetField(TEXT("value"), CurrentValue);
    }

    // Add verification data for the blueprint asset
    McpHandlerUtils::AddVerification(Result, Blueprint);
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                           TEXT("Default value set successfully"), Result);
    return true;
  }

  return false;
}
} // namespace McpBlueprintHandlers
