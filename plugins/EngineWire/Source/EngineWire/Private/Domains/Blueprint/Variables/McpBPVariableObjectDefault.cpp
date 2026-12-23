#include "Domains/Blueprint/Variables/McpBPVariableObjectDefault.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Property/McpPropCdoPropagation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "Foundation/BridgeHelpers/Properties/McpPropApply.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityAuthorization.h"

#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UnrealType.h"

namespace McpBlueprintHandlers {
namespace {
// The followers (placed copies and derived defaults that still held the old default, collected before the write) take
// the new default from the class default object, as the editor's own default edit carries them. Left alone, a copy that
// never changed it read as an override once the default under it moved, and the compile kept the old value on it: a
// behaviour run again with once on left a placed sound trigger playing every time. Copied, not re-imported: a default
// can arrive as export text ("(X=0,Y=0,Z=1200)").
// ponytail: a behaviour rolled back after this (its compile broke, its key mapping failed) restores the Blueprint but
// leaves the followers on the new value; snapshot them with the Blueprint if that ever bites.
void FollowDefault(UObject *CDO, const FProperty *Property, const TArray<UObject *> &Followers) {
  for (UObject *Follower : Followers) {
    Follower->Modify();
    Property->CopyCompleteValue_InContainer(Follower, CDO);
    Follower->PostEditChange();
  }
}

// The followers the new default changes. One that already holds it (the compile gave a new variable's scalar default
// to every copy) is left alone: writing it again marked its level changed, and a level outside a held caller's paths
// had that caller's add_variable refused after the variable was made.
TArray<UObject *> Changing(UObject *CDO, const FProperty *Property, const TArray<UObject *> &Followers) {
  return Followers.FilterByPredicate([CDO, Property](const UObject *Follower) { return !Property->Identical_InContainer(Follower, CDO); });
}

// The class default's value before the write, put back when the write is refused.
struct FKept {
  const FProperty *Property;
  UObject *CDO;
  void *Value;
  FKept(const FProperty *InProperty, UObject *InCDO)
      : Property(InProperty), CDO(InCDO), Value(FMemory::Malloc(InProperty->GetSize(), InProperty->GetMinAlignment())) {
    Property->InitializeValue(Value);
    Property->CopyCompleteValue(Value, Property->ContainerPtrToValuePtr<void>(CDO));
  }
  ~FKept() {
    Property->DestroyValue(Value);
    FMemory::Free(Value);
  }
  // A held caller's write that would change a copy outside its paths is refused, the class default as it was
  // (McpPropertyCdoComponents::ReachesOutsideCaller), as set_property and set_default refuse it.
  bool Refuses(const TArray<UObject *> &Changed, FString &OutError, const TCHAR **OutCode) const {
    if (!McpPropertyCdoComponents::ReachesOutsideCaller(Changed)) {
      return false;
    }
    Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(CDO), Value);
    OutError = McpPropertyCdoComponents::OutsideCopiesRefusal;
    if (OutCode) {
      *OutCode = McpAuthorizationCodes::PathNotPermitted;
    }
    return true;
  }
  // True when the write left the class default holding what it held before it: the last compile gave it the value.
  bool Unchanged() const { return Property->Identical(Value, Property->ContainerPtrToValuePtr<void>(CDO)); }
};

bool IsReal(const FProperty *Property) { return Property->IsA<FDoubleProperty>() || Property->IsA<FFloatProperty>(); }

// A struct of numbers only (FVector, FRotator, FLinearColor, FVector2D, ...): written field by field below.
bool IsNumberStruct(const FProperty *Property) {
  const FStructProperty *Struct = CastField<FStructProperty>(Property);
  if (!Struct || !Struct->Struct) {
    return false;
  }
  for (TFieldIterator<FProperty> It(Struct->Struct); It; ++It) {
    if (!It->IsA<FNumericProperty>() || It->ArrayDim != 1) {
      return false;
    }
  }
  return true;
}

// Value as default text with every real at full precision. The engine exports a float or double with %f, six
// decimals, and the compile rebuilds the class default from this text, so a mean motion of 0.1118033988 came back
// 0.111803 and 1e-7 came back 0. Reals, structs of numbers and arrays of either are written here; anything else is the
// engine's own export (bExact false).
FString ExactText(const FProperty *Property, void *Value, bool &bExact) {
  if (const FDoubleProperty *Double = CastField<FDoubleProperty>(Property)) {
    return McpJsonNumberToString(Double->GetPropertyValue(Value));
  }
  if (const FFloatProperty *Float = CastField<FFloatProperty>(Property)) {
    return McpJsonNumberToString(Float->GetPropertyValue(Value));
  }
  if (IsNumberStruct(Property)) {
    TArray<FString> Fields;
    for (TFieldIterator<FProperty> It(CastField<FStructProperty>(Property)->Struct); It; ++It) {
      Fields.Add(It->GetName() + TEXT("=") + ExactText(*It, It->ContainerPtrToValuePtr<void>(Value), bExact));
    }
    return TEXT("(") + FString::Join(Fields, TEXT(",")) + TEXT(")");
  }
  const FArrayProperty *Array = CastField<FArrayProperty>(Property);
  if (Array && (IsReal(Array->Inner) || IsNumberStruct(Array->Inner))) {
    FScriptArrayHelper Helper(Array, Value);
    TArray<FString> Items;
    for (int32 Item = 0; Item < Helper.Num(); ++Item) {
      Items.Add(ExactText(Array->Inner, Helper.GetRawPtr(Item), bExact));
    }
    return TEXT("(") + FString::Join(Items, TEXT(",")) + TEXT(")");
  }
  if (const FNumericProperty *Numeric = CastField<FNumericProperty>(Property)) {
    if (!Numeric->IsFloatingPoint() && !Numeric->IsEnum()) {
      return FString::Printf(TEXT("%lld"), static_cast<long long>(Numeric->GetSignedIntPropertyValue(Value)));
    }
  }
  bExact = false;
  return FString();
}

// The text a compile rebuilds Value's default from: exact for reals and structs of them, else the engine's own export.
FString VariableDefaultTextOf(const FProperty *Property, void *Value) {
  bool bExact = true;
  FString Text = ExactText(Property, Value, bExact);
  if (!bExact) {
    Text.Reset();
    MCP_PROPERTY_EXPORT_TEXT(Property, Text, Value, nullptr, nullptr, PPF_None);
  }
  return Text;
}
} // namespace

FString McpNewVariableDefaultText(UBlueprint *Blueprint, FName VarName, const TSharedPtr<FJsonValue> &Value) {
  UClass *Skeleton = Blueprint ? Blueprint->SkeletonGeneratedClass.Get() : nullptr;
  FProperty *Property = Skeleton ? Skeleton->FindPropertyByName(VarName) : nullptr;
  UObject *SkeletonDefaults = Property ? Skeleton->GetDefaultObject() : nullptr;
  FString Text, Error;
  if (!SkeletonDefaults || McpJsonScalarToString(Value, Text) || !ApplyJsonValueToProperty(SkeletonDefaults, Property, Value, Error)) {
    return FString();
  }
  return VariableDefaultTextOf(Property, Property->ContainerPtrToValuePtr<void>(SkeletonDefaults));
}

bool McpWriteVariableDefault(UBlueprint *Blueprint, FName VarName,
                             const TSharedPtr<FJsonValue> &Value,
                             FString &OutError, const TCHAR **OutCode, bool *bOutWaits) {
  UObject *CDO = Blueprint && Blueprint->GeneratedClass
                     ? Blueprint->GeneratedClass->GetDefaultObject()
                     : nullptr;
  FProperty *Property =
      CDO ? CDO->GetClass()->FindPropertyByName(VarName) : nullptr;
  const int32 Index = Property ? FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, VarName) : INDEX_NONE;
  if (Index == INDEX_NONE) {
    OutError = FString::Printf(
        TEXT("'%s' is not on the compiled class yet"), *VarName.ToString());
    return false;
  }
  const TArray<UObject *> Followers = McpPropertyCdoPropagation::CollectFollowers(CDO, VarName.ToString());
  const FKept Kept(Property, CDO);
  FString Text;
  const bool bScalar = McpJsonScalarToString(Value, Text);
  if (bScalar) {
    // Empty text is the zero value. The compiler skips an empty default and keeps the class default object's value,
    // so it is cleared there: a String set to "" before would have kept its old text.
    if (Text.IsEmpty()) {
      Property->ClearValue_InContainer(CDO);
    } else if (!FBlueprintEditorUtils::PropertyValueFromString(Property, Text, reinterpret_cast<uint8 *>(CDO), CDO)) {
      OutError = FString::Printf(TEXT("'%s' is not a valid default for variable %s (%s)"), *Text,
                                 *VarName.ToString(), *Property->GetCPPType());
      return false;
    }
  } else {
    CDO->Modify();
    if (!ApplyJsonValueToProperty(CDO, Property, Value, OutError)) {
      return false;
    }
    Text = VariableDefaultTextOf(Property, Property->ContainerPtrToValuePtr<void>(CDO));
  }
  const TArray<UObject *> Changed = Changing(CDO, Property, Followers);
  if (Kept.Refuses(Changed, OutError, OutCode)) {
    return false;
  }
  if (!bScalar) {
    const FString &Pending = Blueprint->NewVariables[Index].DefaultValue;
    // The last compile built the class default and every copy with this value already (a new variable's, from the text
    // McpNewVariableDefaultText gave it): nothing to carry or compile again. A full compile empties the variable's
    // DefaultValue once the class default holds it, so the class default's value before the write is what shows it; a
    // text still waiting for a compile is kept only when it is this value.
    if (Changed.IsEmpty() && Kept.Unchanged() && (Pending.IsEmpty() || Pending.Equals(Text, ESearchCase::CaseSensitive))) {
      return true;
    }
    if (bOutWaits) {
      *bOutWaits = true;
    }
  }
  Blueprint->NewVariables[Index].DefaultValue = Text;
  FollowDefault(CDO, Property, Changed);
  return true;
}

bool McpApplyVariableDefault(UBlueprint *Blueprint, FName VarName,
                             const TSharedPtr<FJsonValue> &Value,
                             FString &OutError, const TCHAR **OutCode) {
  bool bWaits = false;
  if (!McpWriteVariableDefault(Blueprint, VarName, Value, OutError, OutCode, &bWaits)) {
    return false;
  }
  if (bWaits) {
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    McpSafeCompileBlueprint(Blueprint);
  }
  return true;
}

FString McpNewVariableFault(UBlueprint *Blueprint, const FString &VarName, const TSharedPtr<FJsonValue> &Default, const TCHAR *&OutCode) {
  if (FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, FName(*VarName)) == INDEX_NONE) {
    OutCode = TEXT("VARIABLE_NAME_CONFLICT");
    return FString::Printf(TEXT("'%s' collides with an existing member (a component, function or event), so "
                                "it was not added. Pick another variableName."), *VarName);
  }
  FString Error;
  OutCode = TEXT("DEFAULT_NOT_APPLIED");
  if (!Default.IsValid() || Default->Type == EJson::Null || McpApplyVariableDefault(Blueprint, FName(*VarName), Default, Error, &OutCode)) {
    return FString();
  }
  return FString::Printf(TEXT("Variable '%s' was not added: %s%s"), *VarName, *Error,
                         OutCode == McpAuthorizationCodes::PathNotPermitted ? TEXT("")
                             : TEXT(". Give a defaultValue its type accepts, or omit it."));
}
} // namespace McpBlueprintHandlers
