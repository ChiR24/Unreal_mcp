#include "Domains/Property/McpPropTarget.h"
#include "Domains/Property/McpPropActorRefs.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "Domains/ControlActor/McpActorSupport.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPActorBinding.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpOwnTransaction.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Security/McpSafeReflectionTarget.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropElements.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropPath.h"

#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UnrealType.h"

namespace McpPropertyTarget
{
bool IsSupersededTarget(const UObject* Object)
{
  const UClass* Class = Object->GetClass();
  if (McpIsCompileDebrisClass(Class)) {
    return true;
  }
  // A running game keeps its objects in the transient package (GameInstance, a widget); outside it, a Blueprint object
  // there is what a compile moved aside.
  return UBlueprint::GetBlueprintFromClass(Class) && Object->GetOutermost() == GetTransientPackage() &&
         !(McpHandlerUtils::IsPlaySessionRunning());
}

void KeepDeclaredDefault(UBlueprint* Blueprint, UObject* DefaultObject, const FString& PropertyPath)
{
  const FProperty* Variable = DefaultObject->GetClass()->FindPropertyByName(FName(*McpPathHead(PropertyPath)));
  const int32 Index = Variable ? FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, Variable->GetFName()) : INDEX_NONE;
  if (Index == INDEX_NONE) {
    return;
  }
  FString Text;
  MCP_PROPERTY_EXPORT_TEXT(Variable, Text, Variable->ContainerPtrToValuePtr<void>(DefaultObject), nullptr, nullptr, PPF_None);
  FMcpOwnTransaction::Record(Blueprint); // into the undo step the write is in
  Blueprint->NewVariables[Index].DefaultValue = Text;
}

bool FindOnCurrentDefault(UBlueprint* Blueprint, const FString& PropertyPath, UObject*& OutObject,
                          FProperty*& OutProperty, void*& OutContainer, FName SubobjectName)
{
  UClass* Current = Blueprint->GeneratedClass;
  UObject* Fresh = Current ? Current->GetDefaultObject() : nullptr;
  if (Fresh && !SubobjectName.IsNone()) {
    Fresh = Fresh->GetDefaultSubobjectByName(SubobjectName);
  }
  void* Container = nullptr;
  FString ResolvedPath, Error;
  FProperty* Found = nullptr;
  if (Fresh && McpPathHasElements(PropertyPath)) {
    FMcpElementPath Element;
    Found = McpResolveElementPath(Fresh, PropertyPath, false, Element) ? Element.Property : nullptr;
    Container = Element.Container;
  } else if (Fresh) {
    Found = McpResolvePropertyPath(Fresh, PropertyPath, Container, ResolvedPath, Error);
  }
  if (!Found || !Container) {
    return false;
  }
  OutObject = Fresh;
  OutProperty = Found;
  OutContainer = Container;
  return true;
}

UObject* LoadBlueprintDefaultsOrReply(UEngineWireSubsystem& Bridge, const FString& RequestId,
                                      TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& BlueprintPath,
                                      UBlueprint*& OutBlueprint, FString& OutNormalizedPath)
{
  FString LoadError;
  OutBlueprint = LoadBlueprintAsset(BlueprintPath, OutNormalizedPath, LoadError);
  if (!OutBlueprint) {
    Bridge.SendAutomationError(Socket, RequestId,
        FString::Printf(TEXT("Blueprint not found: %s (%s)"), *BlueprintPath, *LoadError),
        TEXT("BLUEPRINT_NOT_FOUND"));
    return nullptr;
  }
  UClass* GeneratedClass = OutBlueprint->GeneratedClass;
  UObject* Defaults = GeneratedClass ? GeneratedClass->GetDefaultObject() : nullptr;
  if (!Defaults) {
    Bridge.SendAutomationError(Socket, RequestId,
        GeneratedClass ? TEXT("Failed to get Class Default Object") : TEXT("Blueprint has no GeneratedClass (not compiled?)"),
        TEXT("CDO_NOT_FOUND"));
  }
  return Defaults;
}

bool ResolvePropertyTarget(UEngineWireSubsystem& Bridge, const FString& RequestId,
                           const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
                           FPropertyTarget& Out)
{
  if (!Payload.IsValid()) {
    Bridge.SendAutomationError(Socket, RequestId, TEXT("Property request payload missing."), TEXT("INVALID_PAYLOAD"));
    return false;
  }
  Payload->TryGetStringField(TEXT("objectPath"), Out.ObjectPath);
  Out.ObjectPath.TrimStartAndEndInline();
  Payload->TryGetStringField(TEXT("blueprintPath"), Out.BlueprintPath);
  Out.BlueprintPath.TrimStartAndEndInline();
  if (Out.ObjectPath.IsEmpty() && Out.BlueprintPath.IsEmpty()) {
    Bridge.SendAutomationError(Socket, RequestId,
                               TEXT("A target is required: objectPath, actorName, name or blueprintPath."),
                               TEXT("INVALID_OBJECT"));
    return false;
  }
  Payload->TryGetStringField(TEXT("propertyName"), Out.PropertyName);
  Out.PropertyName.TrimStartAndEndInline();
  if (Out.PropertyName.IsEmpty()) {
    Payload->TryGetStringField(TEXT("propertyPath"), Out.PropertyName);
    Out.PropertyName.TrimStartAndEndInline();
  }
  if (Out.PropertyName.IsEmpty()) {
    Bridge.SendAutomationError(Socket, RequestId, TEXT("propertyName or propertyPath is required."),
                               TEXT("INVALID_PROPERTY"));
    return false;
  }
  // componentName CameraBoom with propertyName TargetArmLength is CameraBoom.TargetArmLength, which may be sent as well.
  const FString Component = GetJsonStringField(Payload, TEXT("componentName")).TrimStartAndEnd();
  if (!Component.IsEmpty() && !Out.PropertyName.StartsWith(Component + TEXT("."))) {
    Out.PropertyName = Component + TEXT(".") + Out.PropertyName;
  }

  if (!Out.BlueprintPath.IsEmpty()) {
    FString NormalizedPath;
    Out.RootObject = LoadBlueprintDefaultsOrReply(Bridge, RequestId, Socket, Out.BlueprintPath, Out.Blueprint, NormalizedPath);
    if (!Out.RootObject) {
      return false;
    }
    Out.ObjectPath = Out.RootObject->GetPathName();
  } else {
    FString ResolvedPath;
    Out.RootObject = McpHandlerUtils::ResolveObjectFromPath(Out.ObjectPath, &ResolvedPath);
    if (!Out.RootObject) {
      Bridge.SendAutomationError(Socket, RequestId,
          McpHandlerUtils::DescribeObjectNotFound(Out.ObjectPath), TEXT("OBJECT_NOT_FOUND"));
      return false;
    }
    // A destroyed actor stays findable by path until garbage collection, and read as if it were still in the game.
    const AActor* Gone = Cast<AActor>(Out.RootObject);
    if (Gone && (!IsValid(Gone) || Gone->IsActorBeingDestroyed())) {
      Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s was destroyed; what it held went with it"),
          *Out.ObjectPath), TEXT("ACTOR_DESTROYED"));
      return false;
    }
    if (!ResolvedPath.IsEmpty()) {
      Out.ObjectPath = ResolvedPath;
    }
    // The Blueprint asset's own path (/Game/X/BP_Foo) means its class defaults unless the property is the asset's: a
    // read of "CharacterMovement.MaxWalkSpeed" there failed as "not found in scope 'Blueprint'".
    FString Head = Out.PropertyName, Rest;
    Out.PropertyName.Split(TEXT("."), &Head, &Rest);
    UBlueprint* AsBlueprint = Cast<UBlueprint>(Out.RootObject);
    if (AsBlueprint && AsBlueprint->GeneratedClass && !FindFProperty<FProperty>(AsBlueprint->GetClass(), FName(*Head))) {
      Out.RootObject = AsBlueprint->GeneratedClass->GetDefaultObject();
      Out.ObjectPath = Out.RootObject->GetPathName();
    }
    // So does its generated class's path (/Game/X/GE_Heal.GE_Heal_C): an effect's Modifiers read there failed as not
    // found, a property of the class object being asked for.
    UClass* AsClass = Cast<UClass>(Out.RootObject);
    if (AsClass && UBlueprint::GetBlueprintFromClass(AsClass) && !FindFProperty<FProperty>(AsClass->GetClass(), FName(*Head))) {
      Out.RootObject = AsClass->GetDefaultObject();
      Out.ObjectPath = Out.RootObject->GetPathName();
    }
    // A caller naming a Blueprint CDO directly (...Default__BP_Foo_C) lands here
    // rather than in the blueprintPath branch. Recover the owning Blueprint so a
    // write is compiled into the class defaults (otherwise every newly spawned
    // instance kept the stale default) and "Component.Property" resolves.
    if (Out.RootObject->HasAnyFlags(RF_ClassDefaultObject)) {
      Out.Blueprint = UBlueprint::GetBlueprintFromClass(Out.RootObject->GetClass());
      // A compile replaces the class and its default object and leaves the old pair in /Engine/Transient as REINST_<Class>,
      // still found by name: the Blueprint's current default object is the one a caller means.
      UClass* Current = Out.Blueprint ? static_cast<UClass*>(Out.Blueprint->GeneratedClass) : nullptr;
      if (Current && Current != Out.RootObject->GetClass()) {
        Out.RootObject = Current->GetDefaultObject();
        Out.ObjectPath = Out.RootObject->GetPathName();
      }
    }
  }

  // Refuse /Script targets before ANY property is read or written. Reads would
  // let a read-only principal export the plugin's own CapabilityToken (the
  // receipt redactor cannot see it under the generic key `value`); writes would
  // let a write-scoped principal set bRequireCapabilityToken=false on the
  // plugin's settings CDO and persist it through PostEditChange().
  if (!McpSafeReflectionTarget::IsAddressable(Out.RootObject)) {
    Bridge.SendAutomationError(Socket, RequestId, McpSafeReflectionTarget::DenyMessage(),
                               McpSafeReflectionTarget::DenyCode());
    return false;
  }
  return true;
}

FString ValueText(FProperty* Property, void* Container)
{
  FString Text;
  MCP_PROPERTY_EXPORT_TEXT(Property, Text, Property->ContainerPtrToValuePtr<void>(Container), nullptr, nullptr, PPF_None);
  return Text;
}

namespace
{
// The component a placed actor's dotted path names first, by the actor property holding it (StaticMeshComponent,
// CharacterMovement) or by its own name (StaticMeshComponent0), with the rest of the path; null otherwise.
UActorComponent* PathComponent(UObject* Root, const FString& Path, FString& OutRest)
{
  AActor* Actor = Cast<AActor>(Root);
  FString Head;
  if (!Actor || !Path.Split(TEXT("."), &Head, &OutRest)) {
    return nullptr;
  }
  return McpFindComponentExactly(Actor, Head);
}
}

bool WriteValue(UObject* Root, const FString& Path, FProperty* Property, void* Container,
                const TSharedPtr<FJsonValue>& Value, FString& OutError, UObject* Holder)
{
  FString Key = Path;
  UActorComponent* Component = Cast<UActorComponent>(Root);
  if (!Component) {
    Component = PathComponent(Root, Path, Key);
  }
  const TSharedPtr<FJsonValue> Written = ActorNamesToPaths(Root, Property, Value);
  if (!Component || !McpIsComponentSetterKey(Component, Key)) {
    UEdGraphNode* Node = Cast<UEdGraphNode>(Holder ? Holder : Root);
    return Node ? McpBlueprintGraphHandlers::McpWriteNodeField(*Node, Container, Property, Written, OutError)
                : ApplyJsonValueToProperty(Container, Property, Written, OutError);
  }
  TSharedPtr<FJsonObject> Bag = MakeShared<FJsonObject>();
  Bag->SetField(Key, Written);
  TArray<FString> Applied, Warnings;
  McpApplyComponentProperties(Component, Bag, Applied, Warnings);
  OutError = FString::Join(Warnings, TEXT("; "));
  return Applied.Num() > 0;
}

FProperty* ResolveForWrite(UObject* Root, const FString& Path, void*& OutContainer, FString& OutResolved, FString& OutError)
{
  FProperty* Property = McpResolvePropertyPath(Root, Path, OutContainer, OutResolved, OutError);
  FString Head, Last = Path;
  Path.Split(TEXT("."), &Head, &Last, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
  if (Property || !(Last.Equals(TEXT("SimulatePhysics"), ESearchCase::IgnoreCase) || Last.Equals(TEXT("bSimulatePhysics"), ESearchCase::IgnoreCase))) {
    return Property;
  }
  FString Unused;
  FProperty* Stored = McpResolvePropertyPath(Root, (Head.IsEmpty() ? FString() : Head + TEXT(".")) + TEXT("BodyInstance.bSimulatePhysics"),
                                             OutContainer, OutResolved, Unused);
  return Stored ? Stored : Property;
}

void NotifyOwners(UObject* Edited)
{
  // A component's actor is left to the caller's own change handling: only instanced subobjects are walked up.
  for (UObject* Owner = Edited && !Edited->IsA<UActorComponent>() ? Edited->GetOuter() : nullptr;
       Owner && !Owner->IsA<UPackage>(); Edited = Owner, Owner = Owner->GetOuter()) {
    FObjectProperty* Holder = nullptr;
    for (TFieldIterator<FObjectProperty> It(Owner->GetClass()); It && !Holder; ++It) {
      if (It->HasAnyPropertyFlags(CPF_InstancedReference) && It->GetObjectPropertyValue_InContainer(Owner) == Edited) {
        Holder = *It;
      }
    }
    if (!Holder) {
      return;
    }
    FPropertyChangedEvent Changed(Holder, EPropertyChangeType::ValueSet);
    Owner->PostEditChangeProperty(Changed);
  }
}

// `saved` used to be hard-coded true while nothing reached disk: the package was only marked dirty, so an InputAction's
// bTriggerWhenPaused set through set_property was gone after the next editor restart.
bool SaveAfterWrite(UObject* Target, UBlueprint* Blueprint, bool bMarkDirty, FString& OutSkipReason)
{
  UPackage* OwningPackage = (Blueprint ? static_cast<UObject*>(Blueprint) : Target)->GetOutermost();
  if (!bMarkDirty) {
    OutSkipReason = TEXT("markDirty was false");
  } else if (OwningPackage->HasAnyPackageFlags(PKG_PlayInEditor) || OwningPackage == GetTransientPackage()) {
    // Checked before ContainsMap: a PIE package holds a map too, and "saved with its level" promised a save that
    // stopping PIE throws away.
    OutSkipReason = TEXT("a running-game or transient object has nothing to save; the change lasts until PIE stops");
  } else if (OwningPackage->ContainsMap()) {
    OutSkipReason = TEXT("level content is saved with its level");
  } else if (McpSafeOperations::IsEngineContentPackage(OwningPackage->GetName())) {
    OutSkipReason = TEXT("engine content is not saved");
  } else if (McpSafeAssetSave(OwningPackage)) {
    return true;
  } else {
    OutSkipReason = TEXT("the package could not be saved; the change is only in memory");
  }
  return false;
}
}
