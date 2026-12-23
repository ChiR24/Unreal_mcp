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

/**
 * True when an add of a new component sets values on it after the compile that adds it: a placement (`transform`, or
 * location, rotation or scale on the operation itself) or a property bag that sets something. By then every placed
 * copy of the Blueprint has the component and follows those values, so they are written to each copy, a copy placed in
 * another team's level too. A mesh or material is set on the new template before that compile, by add_scs_component and
 * a modify_scs add alike: each copy takes it as it is rebuilt, the class's change, and nothing is written to a copy.
 * The one reading both routes ask before they add (PlacedOutsideCaller).
 */
inline bool ScsAddSetsPlacedValues(const TSharedPtr<FJsonObject> &Op)
{
  const auto Given = [&Op](const TCHAR *Key)
  {
    const TSharedPtr<FJsonValue> Value = Op->TryGetField(Key);
    return Value.IsValid() && !Value->IsNull();
  };
  const TSharedPtr<FJsonValue> Properties = Op->TryGetField(TEXT("properties"));
  return Given(TEXT("transform")) || Given(TEXT("location")) || Given(TEXT("rotation")) || Given(TEXT("scale")) ||
         (Properties.IsValid() && Properties->Type == EJson::Object && Properties->AsObject()->Values.Num() > 0);
}

/** A copy of Op without its mesh and material, under every spelling ScsOpMeshPath and ScsOpMaterialPath read. */
inline TSharedPtr<FJsonObject> ScsOpWithoutAssets(const TSharedPtr<FJsonObject> &Op)
{
  const TSharedPtr<FJsonObject> Rest = MakeShared<FJsonObject>(*Op);
  for (const TCHAR *Key : {TEXT("meshPath"), TEXT("mesh_path"), TEXT("staticMesh"), TEXT("materialPath"), TEXT("material_path")})
  {
    Rest->RemoveField(Key);
  }
  return Rest;
}
}
