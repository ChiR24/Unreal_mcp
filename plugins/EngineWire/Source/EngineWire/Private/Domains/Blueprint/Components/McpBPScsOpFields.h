#pragma once

#include "CoreMinimal.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

// What an edit_scs operation names, under the spellings the single-op actions take
// (add_scs_component reads component_class, componentClass and componentType, meshPath and
// mesh_path, materialPath and material_path). One reading for everything that asks what an
// operation is or carries, so the callers cannot disagree about a spelling again.
namespace McpBlueprintHandlers
{
/**
 * The component class an add names. The single-component payload of modify_scs is an add when this
 * is not empty, and the add operation takes its class from it: the promotion counted componentType
 * while the add read only componentClass, and answered "Component class not found".
 */
inline FString ScsOpComponentClass(const TSharedPtr<FJsonObject> &Op)
{
  return McpGetFirstStringField(Op, {TEXT("componentClass"), TEXT("component_class"), TEXT("componentType")});
}

inline FString ScsOpMeshPath(const TSharedPtr<FJsonObject> &Op)
{
  return McpGetFirstStringField(Op, {TEXT("meshPath"), TEXT("mesh_path"), TEXT("staticMesh")});
}

inline FString ScsOpMaterialPath(const TSharedPtr<FJsonObject> &Op)
{
  return McpGetFirstStringField(Op, {TEXT("materialPath"), TEXT("material_path")});
}

/**
 * True when Op carries anything for the modify path to do to a component: a placement, a property
 * bag that sets something, a mesh or a material. A JSON null is nothing, and so is an empty bag. An
 * add asks this before it hands the component it made on; it asked only for the first two, so an
 * add given just a mesh answered success with an empty component.
 */
inline bool ScsOpHasEdits(const TSharedPtr<FJsonObject> &Op)
{
  const TSharedPtr<FJsonValue> Transform = Op->TryGetField(TEXT("transform"));
  const TSharedPtr<FJsonValue> Properties = Op->TryGetField(TEXT("properties"));
  const bool bProperties = Properties.IsValid() && !Properties->IsNull() &&
                           !(Properties->Type == EJson::Object && Properties->AsObject()->Values.Num() == 0);
  return (Transform.IsValid() && !Transform->IsNull()) || bProperties || !ScsOpMeshPath(Op).IsEmpty() ||
         !ScsOpMaterialPath(Op).IsEmpty();
}
}
