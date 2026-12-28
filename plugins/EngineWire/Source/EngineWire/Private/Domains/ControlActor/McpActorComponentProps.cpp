#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/Property/McpPropActorRefs.h"
#include "Domains/Property/McpPropWriteDiff.h"
#include "Foundation/BridgeHelpers/Properties/McpComponentLookup.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropPath.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropElements.h"

namespace {
// A mesh asset has to go through the engine setter, never raw reflection.
// UStaticMeshComponent::ShouldCreateRenderState() returns false while the mesh
// is null, so a component that registered empty has NO render state at all --
// and MarkRenderStateDirty() only flags an existing one, so it does nothing
// here. SetStaticMesh() is what notices that case and calls
// RecreateRenderState_Concurrent(); it also runs the bookkeeping a raw write
// skips (NotifyIfStaticMeshChanged, physics/nav/streaming state, bounds).
// Writing the property directly leaves an actor that reports correct bounds and
// a correct StaticMesh but is never drawn. Returns false when this is not a
// StaticMesh write on a StaticMeshComponent.
bool McpApplyComponentStaticMesh(UActorComponent *Component, const FString &Name,
                                 const TSharedPtr<FJsonValue> &Value, TArray<FString> &OutApplied,
                                 TArray<FString> &OutWarnings) {
  UStaticMeshComponent *MeshComp = Cast<UStaticMeshComponent>(Component);
  FString MeshPath;
  const bool bClearMesh = Value->Type == EJson::Null;
  if (!MeshComp || !Name.Equals(TEXT("StaticMesh"), ESearchCase::IgnoreCase) ||
      !(bClearMesh || McpHandlerUtils::TryGetJsonValueString(Value, MeshPath))) {
    return false;
  }
  UStaticMesh *NewMesh = nullptr;
  if (!MeshPath.IsEmpty()) {
    NewMesh = LoadObject<UStaticMesh>(nullptr, *MeshPath);
    if (!NewMesh) {
      OutWarnings.Add(FString::Printf(
          TEXT("Failed to set %s: no static mesh could be loaded from %s"), *Name, *MeshPath));
      return true;
    }
  }
  MeshComp->SetStaticMesh(NewMesh);
  OutApplied.Add(Name);
  return true;
}

// The engine attaches no static part to one that may move: it lets go of the part with a line in the log, and from then on the
// part stands at the level's origin. An empty actor's own root is made static with its part; of any other the answer is what
// stands in the way. False when the part cannot be static.
bool McpParentLetsItBeStatic(const USceneComponent &Part, TArray<FString> &OutApplied, TArray<FString> &OutWarnings) {
  USceneComponent *const Parent = Part.GetAttachParent();
  if (!Parent || Parent->Mobility == EComponentMobility::Static) {
    return true;
  }
  if (Parent->GetClass() != USceneComponent::StaticClass() || Parent->CreationMethod != EComponentCreationMethod::Instance || Parent->GetAttachParent()) {
    OutWarnings.Add(FString::Printf(TEXT("Failed to set Mobility: %s hangs on %s, which may move, and a static part hangs on static ones only. Set that one's Mobility first"),
                                    *Part.GetName(), *Parent->GetName()));
    return false;
  }
  Parent->Modify();
  Parent->SetMobility(EComponentMobility::Static);
  OutApplied.Add(Parent->GetName() + TEXT(".Mobility"));
  return true;
}
} // namespace

bool McpIsComponentSetterKey(const UActorComponent *Component, const FString &Name) {
  const auto Is = [&Name](const TCHAR *Key) { return Name.Equals(Key, ESearchCase::IgnoreCase); };
  return (Cast<USceneComponent>(Component) && Is(TEXT("Mobility"))) ||
         (Cast<UPrimitiveComponent>(Component) && (Is(TEXT("SimulatePhysics")) || Is(TEXT("bSimulatePhysics")))) ||
         (Cast<UStaticMeshComponent>(Component) && Is(TEXT("StaticMesh"))) || McpIsCollisionSetterKey(Component, Name);
}

void McpApplyComponentProperties(UActorComponent *Component, const TSharedPtr<FJsonObject> &Properties,
                                 TArray<FString> &OutApplied, TArray<FString> &OutWarnings) {
  // PRIORITY: Apply Mobility FIRST. Physics simulation fails on a Static
  // component, so the key is found case-insensitively before anything else.
  for (const auto &Pair : Properties->Values) {
    const FString PropertyName(*Pair.Key);
    if (!PropertyName.Equals(TEXT("Mobility"), ESearchCase::IgnoreCase)) {
      continue;
    }
    USceneComponent *SC = Cast<USceneComponent>(Component);
    FString EnumVal;
    double Number = 0.0;
    int64 Val = INDEX_NONE;
    if (McpHandlerUtils::TryGetJsonValueString(Pair.Value, EnumVal)) {
      Val = StaticEnum<EComponentMobility::Type>()->GetValueByNameString(EnumVal);
    } else if (Pair.Value->TryGetNumber(Number)) {
      Val = static_cast<int64>(Number);
    }
    // A value that did not land used to vanish without a warning.
    if (SC && Val >= EComponentMobility::Static && Val <= EComponentMobility::Movable) {
      if (Val != EComponentMobility::Static || McpParentLetsItBeStatic(*SC, OutApplied, OutWarnings)) {
        SC->SetMobility(static_cast<EComponentMobility::Type>(Val));
        OutApplied.Add(PropertyName);
      }
    } else {
      OutWarnings.Add(FString::Printf(
          TEXT("Failed to set %s: expects Static, Stationary or Movable on a scene component"), *PropertyName));
    }
    break;
  }

  bool bPhysicsChanged = false;
  for (const auto &Pair : Properties->Values) {
    const FString PropertyName(*Pair.Key);
    if (PropertyName.Equals(TEXT("Mobility"), ESearchCase::IgnoreCase))
      continue;

    if (PropertyName.Equals(TEXT("SimulatePhysics"), ESearchCase::IgnoreCase) ||
        PropertyName.Equals(TEXT("bSimulatePhysics"), ESearchCase::IgnoreCase)) {
      UPrimitiveComponent *Prim = Cast<UPrimitiveComponent>(Component);
      bool bVal = false;
      if (Prim && Pair.Value->TryGetBool(bVal)) {
        Prim->SetSimulatePhysics(bVal);
        OutApplied.Add(PropertyName);
        continue;
      }
    }

    if (McpApplyComponentStaticMesh(Component, PropertyName, Pair.Value, OutApplied, OutWarnings)) {
      continue;
    }

    FString ApplyError;
    if (McpIsCollisionSetterKey(Component, PropertyName)) {
      if (McpApplyCollisionSetterKey(Component, PropertyName, Pair.Value, ApplyError))
        OutApplied.Add(PropertyName);
      else
        OutWarnings.Add(FString::Printf(TEXT("Failed to set %s: %s"), *PropertyName, *ApplyError));
      continue;
    }

    // The shared resolver the read path uses: dotted struct paths at any depth
    // (BodyInstance.bNotifyRigidBodyCollision) and bare nested member names.
    void *Container = nullptr;
    FString ResolvedPath;
    FProperty *Property = McpResolvePropertyPath(Component, PropertyName, Container, ResolvedPath, ApplyError);
    if (!Property || !Container) {
      OutWarnings.Add(FString::Printf(TEXT("Property not found: %s (%s)"), *PropertyName, *ApplyError));
      continue;
    }
    if (ApplyJsonValueToProperty(Container, Property, McpPropertyTarget::ActorNamesToPaths(Component, Property, Pair.Value), ApplyError)) {
      OutApplied.Add(PropertyName);
      // A raw write into BodyInstance never reaches the physics scene on its own.
      bPhysicsChanged |= ResolvedPath.StartsWith(TEXT("BodyInstance."));
      // The details panel names the property it changed; with nothing posted, a component that works one value out from
      // another in its own change handling kept the old one, and the change journal saw no property. No PreEditChange:
      // its reregister context reruns the construction script, which replaces the component under the caller.
      McpNotifyPathWrite(Component, ResolvedPath, Property);
    } else {
      OutWarnings.Add(FString::Printf(TEXT("Failed to set %s: %s"), *PropertyName, *ApplyError));
    }
  }
  if (bPhysicsChanged && Component->IsPhysicsStateCreated()) {
    Component->RecreatePhysicsState();
  }
}

// A spawn_batch item's properties, on the actor the item spawned: its root component, or the one componentName names.
// A row of lights placed in one batch then took an edit_component call per light for its colour and intensity. Another
// component's goes to that one by its name: CameraComponent.FieldOfView.
FString McpApplySpawnItemProperties(AActor *Actor, const TSharedPtr<FJsonObject> &Item) {
  const TSharedPtr<FJsonObject> *Properties = nullptr;
  if (!Actor || !Item->TryGetObjectField(TEXT("properties"), Properties) || !Properties || !(*Properties).IsValid() ||
      (*Properties)->Values.Num() == 0) {
    return FString();
  }
  FString ComponentName;
  Item->TryGetStringField(TEXT("componentName"), ComponentName);
  UActorComponent *Component =
      ComponentName.IsEmpty() ? Actor->GetRootComponent() : FindComponentByName(Actor, ComponentName);
  if (!Component) {
    return ComponentName.IsEmpty() ? FString(TEXT("the actor has no root component to take properties"))
                                   : McpNoComponentMessage(Actor, ComponentName);
  }
  TMap<FString, TSharedPtr<FJsonObject>> Parts;
  for (const auto &Pair : (*Properties)->Values) {
    FString Name(*Pair.Key), Part, Rest;
    const bool bNamed = Name.Split(TEXT("."), &Part, &Rest) && McpFindComponentExactly(Actor, Part);
    TSharedPtr<FJsonObject> &Into = Parts.FindOrAdd(bNamed ? Part : FString());
    Into = Into.IsValid() ? Into : MakeShared<FJsonObject>();
    Into->SetField(bNamed ? Rest : Name, Pair.Value);
  }
  TArray<FString> Applied, Warnings;
  for (const TPair<FString, TSharedPtr<FJsonObject>> &Each : Parts) {
    if (UActorComponent *To = Each.Key.IsEmpty() ? Component : McpFindComponentExactly(Actor, Each.Key)) {
      To->Modify();
      McpApplyComponentProperties(To, Each.Value, Applied, Warnings);
      McpRefreshComponentAfterEdit(To);
    }
  }
  return FString::Join(Warnings, TEXT("; "));
}

bool McpSendComponentPropertyShortfall(UEngineWireSubsystem &Bridge,
                                       TSharedPtr<FMcpBridgeWebSocket> Socket, const FString &RequestId,
                                       const TArray<FString> &Applied, const TArray<FString> &Warnings,
                                       const TSharedPtr<FJsonObject> &Data, const FString &Prefix) {
  if (Warnings.Num() == 0) {
    return false;
  }
  Data->SetArrayField(TEXT("warnings"), McpHandlerUtils::ToJsonStringArray(Warnings));
  // Nothing asked for could be written: that is a failure, not an update.
  if (Applied.Num() == 0) {
    Bridge.SendAutomationResponse(
        Socket, RequestId, false,
        Prefix + FString::Printf(TEXT("No component properties were applied: %s"), *FString::Join(Warnings, TEXT("; "))),
        Data, TEXT("PROPERTY_CONVERSION_FAILED"));
    return true;
  }
  // A partial apply is a failure (PARTIAL_FAILURE) carrying the applied list;
  // a `warnings` array next to success:true went unread.
  Data->SetBoolField(TEXT("partial"), true);
  Bridge.SendAutomationResponse(
      Socket, RequestId, false,
      Prefix + FString::Printf(TEXT("Applied %d of %d component properties (%d failed): %s"), Applied.Num(),
                      Applied.Num() + Warnings.Num(), Warnings.Num(), *FString::Join(Warnings, TEXT("; "))),
      Data, TEXT("PARTIAL_FAILURE"));
  return true;
}

bool UEngineWireSubsystem::HandleControlActorSetComponentProperties(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString TargetName;
  Payload->TryGetStringField(TEXT("actorName"), TargetName);
  if (TargetName.IsEmpty() && !Payload->HasField(TEXT("actorNames"))) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              TEXT("actorName (or actorNames) required"), nullptr);
    return true;
  }

  FString ComponentName;
  if (!McpReadRequiredField(this, Socket, RequestId, Payload, TEXT("componentName"), ComponentName))
    return true;

  TSharedPtr<FJsonObject> PropertiesObject;
  const TSharedPtr<FJsonObject> *PropertiesPtr = nullptr;
  if (Payload->TryGetObjectField(TEXT("properties"), PropertiesPtr) &&
      PropertiesPtr && PropertiesPtr->IsValid()) {
    PropertiesObject = *PropertiesPtr;
  } else {
    // propertyPath (a dotted path, BodyInstance.bSimulatePhysics) names one property as propertyName does: the
    // resolver below walks dotted paths; propertyName wins when both are sent.
    FString PropertyName;
    if (!Payload->TryGetStringField(TEXT("propertyName"), PropertyName) || PropertyName.IsEmpty()) {
      Payload->TryGetStringField(TEXT("propertyPath"), PropertyName);
    }
    const TSharedPtr<FJsonValue> ValueField = Payload->TryGetField(TEXT("value"));
    if (PropertyName.IsEmpty() || !ValueField.IsValid()) {
      SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                                TEXT("properties object, or propertyName or propertyPath with value, required"), nullptr);
      return true;
    }
    PropertiesObject = MakeShared<FJsonObject>();
    PropertiesObject->SetField(PropertyName, ValueField);
  }

  TArray<AActor *> Actors;
  TArray<FString> Missing;
  if (McpResolveActorNames(Payload, [this](const FString &Name) { return FindActorByName(Name); }, Actors, Missing)) {
    McpSetComponentPropertiesOnActors(*this, Socket, RequestId, Actors, Missing, ComponentName, PropertiesObject);
    return true;
  }

  AActor *Found = FindActorNamedOrReply(TargetName, RequestId, Socket);
  if (!Found)
    return true;

  UActorComponent *TargetComponent = FindComponentByName(Found, ComponentName);
  if (!TargetComponent) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("COMPONENT_NOT_FOUND"),
                              McpNoComponentMessage(Found, ComponentName), nullptr);
    return true;
  }

  TArray<FString> AppliedProperties;
  TArray<FString> PropertyWarnings;
  // One undo step, as the actorNames form takes: Modify() with no transaction open recorded nothing.
  TargetComponent->SetFlags(RF_Transactional);
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Set Component Properties")),
                                          EMcpMutationDurability::EditorStateOnly, TArray<UObject *>{TargetComponent});
  TargetComponent->Modify();
  TArray<FString> Keys;
  for (const auto &Pair : PropertiesObject->Values) Keys.Add(FString(*Pair.Key));
  const McpPropertyDiff::FSnapshot Before = McpPropertyDiff::Take(TargetComponent, Keys);
  McpApplyComponentProperties(TargetComponent, PropertiesObject, AppliedProperties, PropertyWarnings);

  // Some properties change whether the component renders at all; the helper
  // re-registers or rebuilds the render state accordingly.
  McpRefreshComponentAfterEdit(TargetComponent);
  TargetComponent->MarkPackageDirty();

  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  // Report whether the component ended up with a render state. Without this the
  // response cannot distinguish "property written" from "component will draw",
  // which is the exact gap that let a mesh assignment look successful while the
  // actor stayed invisible.
  if (Cast<UPrimitiveComponent>(TargetComponent)) {
    Data->SetBoolField(TEXT("renderStateCreated"),
                       TargetComponent->IsRenderStateCreated());
  }
  if (AppliedProperties.Num() > 0) {
    Data->SetArrayField(TEXT("applied"), McpHandlerUtils::ToJsonStringArray(AppliedProperties));
  }
  // Each key as a diff, as set_property's properties rows: the value it left, and before or unchanged.
  Data->SetArrayField(TEXT("properties"), McpPropertyDiff::Rows(TargetComponent, Before, AppliedProperties));
  Transaction.DescribeInto(Data);
  McpHandlerUtils::AddVerification(Data, Found);

  if (McpSendComponentPropertyShortfall(*this, Socket, RequestId, AppliedProperties, PropertyWarnings, Data)) {
    return true;
  }
  SendAutomationResponse(Socket, RequestId, true, TEXT("Component properties updated"), Data);
  return true;
}
