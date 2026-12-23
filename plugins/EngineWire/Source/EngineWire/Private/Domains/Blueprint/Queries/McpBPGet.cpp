#include "Domains/Blueprint/McpBPActionContext.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPDiag.h"

#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropPath.h"
#include "Foundation/Reflection/McpPropertyReflection.h"

namespace McpBlueprintHandlers {
bool HandleBlueprintGet(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  if (ActionMatchesPattern(TEXT("get_blueprint")) || ActionMatchesPattern(TEXT("get"))) {
    FString Path = RequireBlueprintPath(Context, TEXT("blueprint_get"));
    if (Path.IsEmpty()) {
      return true;
    }

    FString Normalized;
    FString Err;
    UBlueprint *BP = LoadBlueprintAsset(Path, Normalized, Err);
    if (!BP) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             Err.IsEmpty() ? FString(TEXT("Blueprint not found")) : Err,
                             TEXT("NOT_FOUND"));
      return true;
    }
    const TSharedPtr<FJsonObject> Entry = FEngineWire_BuildBlueprintSnapshot(
        BP, !Normalized.TrimStartAndEnd().IsEmpty() ? Normalized : Path);

    // One value, typed as inspect get_property reads it and set_default takes it back: a list came as escaped text, and
    // "False" is true to a script's (if ...).
    FString PropertyName;
    LocalPayload->TryGetStringField(TEXT("propertyName"), PropertyName);
    PropertyName.TrimStartAndEndInline();
    if (!PropertyName.IsEmpty() && Entry.IsValid()) {
      // Off the class default object: the Blueprint's own variables and what it inherits (AutoPossessAI, MaxWalkSpeed).
      UClass *Generated = BP->GeneratedClass.Get();
      FProperty *CdoProperty =
          Generated ? Generated->FindPropertyByName(*PropertyName) : nullptr;
      TSharedPtr<FJsonValue> PropertyValue = CdoProperty
          ? McpPropertyReflection::ExportPropertyToJsonValueOrText(Generated->GetDefaultObject(), CdoProperty) : nullptr;
      // A variable not compiled in yet has the default it was authored with.
      const TSharedPtr<FJsonObject> *Defaults = nullptr;
      if (!PropertyValue.IsValid() && Entry->TryGetObjectField(TEXT("defaults"), Defaults) && Defaults &&
          (*Defaults).IsValid()) {
        PropertyValue = (*Defaults)->TryGetField(PropertyName);
      }
      // "Shield.bVisible": an SCS component's template is not a CDO property,
      // so one component default took an inspect call per component to read.
      FString ComponentName, ComponentPath;
      if (!PropertyValue.IsValid() && Generated &&
          PropertyName.Split(TEXT("."), &ComponentName, &ComponentPath)) {
        // A parent Blueprint's part too, as this Blueprint's override of it has it (a child's restyled part).
        USCS_Node *Node = nullptr;
        McpPropertyCdoComponents::ForEachScsNode(BP, [&](USCS_Node *Candidate, bool) {
          Node = Candidate->GetVariableName().ToString().Equals(ComponentName, ESearchCase::IgnoreCase) ? Candidate : nullptr;
          return Node == nullptr;
        });
        UObject *Template = Node ? McpPropertyCdoComponents::EffectiveTemplate(BP, Node) : nullptr;
        // A component the native parent creates (a Character's movement) is a
        // default subobject of the CDO, not an SCS node, so "CharMoveComp.
        // JumpZVelocity" and "CharacterMovement.JumpZVelocity" both missed. Take
        // it by its object name, else by the property that holds it.
        UObject *CDO = Generated->GetDefaultObject();
        if (!Template) {
          Template = CDO->GetDefaultSubobjectByName(FName(*ComponentName));
        }
        if (FObjectProperty *Holder = Template ? nullptr : FindFProperty<FObjectProperty>(Generated, *ComponentName)) {
          Template = Holder->GetObjectPropertyValue_InContainer(CDO);
        }
        void *Container = nullptr;
        FString PathError, ResolvedPath;
        // The shared resolver edit_scs set_property writes through.
        if (FProperty *Prop = Template ? McpResolvePropertyPath(Template, ComponentPath, Container, ResolvedPath, PathError) : nullptr) {
          PropertyValue = McpPropertyReflection::ExportPropertyToJsonValueOrText(Container, Prop);
        }
      }
      if (!PropertyValue.IsValid()) {
        TSharedPtr<FJsonObject> Resp = MakeShared<FJsonObject>();
        Resp->SetStringField(TEXT("blueprintPath"), Path);
        Resp->SetStringField(TEXT("propertyName"), PropertyName);
        // An entry of a list (Modifiers[0].ModifierOp) is read where element paths are: inspect get_property on the
        // class default object, which a small model could not find from this refusal.
        const FString Elements = PropertyName.Contains(TEXT("[")) && Generated
            ? FString::Printf(TEXT(" A list entry is read by inspect get_property with objectPath '%s' and this propertyName."), *Generated->GetDefaultObject()->GetPathName())
            : FString();
        Bridge.SendAutomationResponse(
            RequestingSocket, RequestId, false,
            FString::Printf(TEXT("Property '%s' not found on blueprint (its variables, CDO properties and, as Component.Property, its components' defaults are searched).%s Its variables: %s."), *PropertyName, *Elements, *McpBlueprintVariableList(Generated)),
            Resp, TEXT("PROPERTY_NOT_FOUND"));
        return true;
      }
      // Just the value: the whole summary (variables, components, graphs)
      // used to ride along with every single-property read.
      TSharedPtr<FJsonObject> Lean = MakeShared<FJsonObject>();
      FString AssetPath;
      if (Entry->TryGetStringField(TEXT("assetPath"), AssetPath)) {
        Lean->SetStringField(TEXT("assetPath"), AssetPath);
      }
      Lean->SetField(TEXT("propertyValue"), PropertyValue);
      Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                                    FString::Printf(TEXT("Read %s"), *PropertyName), Lean, FString());
      return true;
    }

    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                           TEXT("Blueprint fetched"), Entry, FString());
    return true;
  }

  return false;
}
} // namespace McpBlueprintHandlers
