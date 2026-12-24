#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "UObject/UnrealType.h"
#include "Foundation/Reflection/McpPropertyReflection.h"

static inline bool ApplyJsonValueToProperty(void *TargetContainer, FProperty *Property,
                                            const TSharedPtr<FJsonValue> &ValueField,
                                            FString &OutError);

#include "Foundation/BridgeHelpers/Properties/McpPropApplyObjects.h"
#include "Foundation/BridgeHelpers/Properties/McpPropApplyArrays.h"
#include "Foundation/BridgeHelpers/Properties/McpPropKeptValue.h"
#include "Foundation/BridgeHelpers/Properties/McpPropRefGuard.h"

// The write itself; ApplyJsonValueToProperty below holds what it references to the caller's paths.
static inline bool McpApplyJsonValueUnheld(void *TargetContainer, FProperty *Property,
                                           const TSharedPtr<FJsonValue> &ValueField,
                                           FString &OutError) {
  OutError.Empty();
  if (!TargetContainer || !Property || !ValueField) {
    OutError = TEXT("Invalid target, property or value");
    return false;
  }
  // FValueOrBBKey_* (UE 5.5+ behaviour-tree/state-tree settings such as BTTask_Wait::WaitTime)
  // are structs wrapping a DefaultValue plus an optional blackboard key. A scalar JSON value
  // targets the DefaultValue; an object still goes through the generic struct path.
  if (FStructProperty *StructProperty = CastField<FStructProperty>(Property)) {
    if (StructProperty->Struct && StructProperty->Struct->GetName().StartsWith(TEXT("ValueOrBBKey_")) &&
        ValueField->Type != EJson::Object && ValueField->Type != EJson::Array) {
      if (FProperty *DefaultValueProperty = StructProperty->Struct->FindPropertyByName(TEXT("DefaultValue"))) {
        void *StructContainer = StructProperty->ContainerPtrToValuePtr<void>(TargetContainer);
        return ApplyJsonValueToProperty(StructContainer, DefaultValueProperty, ValueField, OutError);
      }
    }
  }
  // Scalars share the reflection importer: strict integer ranges, validated enums.
  if (Property->IsA<FNumericProperty>() || Property->IsA<FBoolProperty>() ||
      Property->IsA<FStrProperty>() || Property->IsA<FNameProperty>() ||
      Property->IsA<FTextProperty>() || Property->IsA<FEnumProperty>()) {
    return McpPropertyReflection::ApplyJsonValueToProperty(TargetContainer, Property, ValueField, OutError);
  }
  if (ApplyJsonObjectValueToProperty(TargetContainer, Property, ValueField, OutError)) {
    return true;
  }
  if (!OutError.IsEmpty()) {
    return false;
  }
  if (ApplyJsonArrayValueToProperty(TargetContainer, Property, ValueField, OutError)) {
    return true;
  }
  if (!OutError.IsEmpty()) {
    return false;
  }
  if (ApplyJsonMapOrSetValueToProperty(TargetContainer, Property, ValueField, OutError)) {
    return true;
  }
  if (!OutError.IsEmpty()) {
    return false;
  }
  OutError = TEXT("Unsupported property type for JSON assignment");
  return false;
}

static inline bool ApplyJsonValueToProperty(void *TargetContainer, FProperty *Property,
                                            const TSharedPtr<FJsonValue> &ValueField,
                                            FString &OutError) {
  // A reference the write adds anywhere in the value (a struct's export text, an element) is held to the caller,
  // a failed write's too: the engine's struct converter keeps the fields it set before the one it could not. Those are
  // put back then, whoever wrote.
  const FMcpStructBefore Before(TargetContainer, Property);
  const McpPropRefGuard::FGuard Refs(TargetContainer, Property);
  const bool bWritten = McpApplyJsonValueUnheld(TargetContainer, Property, ValueField, OutError);
  return Before.Settle(Refs.Held(OutError) && bWritten);
}
