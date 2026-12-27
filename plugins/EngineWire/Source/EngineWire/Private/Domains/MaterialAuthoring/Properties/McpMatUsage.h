#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Materials/MaterialInterface.h"

class UActorComponent;
class UEdGraphPin;
class UInstancedStaticMeshComponent;
class USkeletalMesh;
class UStaticMesh;

// A material draws on a kind of mesh (skeletal, instanced, spline, ...) only with that usage flag. The editor sets a
// missing flag when it draws such a mesh outside Play, but never saves it, so a mesh a tool made looked right in the
// editor and drew the default material in Play and in a cooked game. A tool that gives a mesh its materials sets the
// flag itself (as set_material_usage does) and saves it with the mesh.
namespace McpMaterialUsage
{
struct FEnsured
{
    // The usage's name, for a reply.
    FString Usage;
    // Flag owners that took the flag now, or held it unsaved, and are not saved yet (the material, or before UE 5.8 an
    // instance's base).
    TArray<UMaterialInterface*> Set;
    // "<flag owner> (<usage>): why" for each owner left without the flag.
    TArray<FString> Missing;
};

// The material that takes a usage Material lacks: the one whose shaders it draws with. From UE 5.8 an instance can hold a flag itself,
// and then compiles shaders of its own: nineteen colours of one material on Nanite meshes, nineteen sets. It holds it all the same
// where it has a set already, where its parent may not be changed, and where many other instances with sets of their own would
// compile again for the parent's flag. Before 5.8 it is the base material, which holds its instances' flags.
UMaterialInterface* FlagOwner(UMaterialInterface* Material, EMaterialUsage Usage);

// Gives every material's flag owner the usage. Engine content, a running Play session and an owner outside the paths
// of the caller whose request runs are left as they are and named in Missing, as is an owner the engine refuses (a domain that draws on no mesh, or Automatically Set Usage in
// Editor turned off on its base material).
FEnsured Ensure(TConstArrayView<UMaterialInterface*> Materials, EMaterialUsage Usage);

// Saves an owner Ensure gave the flag, marking its package dirty first: the engine sets a missing flag while a mesh loads
// without being able to mark the package, and a save that passes over clean packages left that flag in memory only.
// False when the asset could not be saved.
ENGINEWIRE_API bool SaveOwner(UMaterialInterface* Owner);

// Whether Owner holds the flag in memory while its asset file lacks it: the editor sets a missing flag while it draws
// outside Play and leaves it unsaved, so Ensure saves such an owner too (system_control validate_assets reads the same).
bool Pending(UMaterialInterface* Owner, EMaterialUsage Usage);

// A material a Blueprint gives a mesh component at run time (Set Material, Set Material By Name, Create Dynamic
// Material Instance: a component function with a material as the node's own value) is never drawn there by the editor
// outside Play, so nothing sets the usage that component needs (McpMatUsageGraph.cpp): what its class draws as
// (skeletal, instanced, spline), and what the component itself adds, one use each: Nanite for a static mesh with
// Nanite on, MorphTargets for a slot a morph target moves.
struct FRunTimeUse
{
    UMaterialInterface* Material = nullptr;
    EMaterialUsage Usage = MATUSAGE_SkeletalMesh;
    FString Node;  // "<graph>.<node title>"
};
TArray<FRunTimeUse> RunTimeUses(const UBlueprint* Blueprint);

// The component a node's target pin reads when that is a Get of one of the Blueprint's own component variables: its
// template in the construction script of the Blueprint or of a parent Blueprint, or on the class default object (a
// native parent's component). Null for any other source (McpMatUsageTarget.cpp).
const UActorComponent* TargetTemplate(const UBlueprint* Blueprint, const UEdGraphPin* Self);

// Whether the component is a static mesh component that draws with Nanite: its own mesh has Nanite on, or one of
// Given has (the meshes it is handed at run time).
bool DrawsNanite(const UActorComponent* Part, TConstArrayView<const UStaticMesh*> Given);

// The material slots of a skeletal mesh that one of its morph targets moves vertices of. With such a morph playing the
// engine checks those slots' materials for the MorphTargets usage and draws the default material where it is missing
// (USkinnedMeshComponent::UpdateMorphMaterialUsageOnProxy), whatever SkeletalMesh says.
TSet<int32> MorphSlots(const USkeletalMesh* Mesh);

// Whether a morph target of the skeletal mesh component's mesh moves Slot (any slot at all when Slot is INDEX_NONE).
bool MorphsSlot(const UActorComponent* Part, int32 Slot);

// The morph target usage for what the mesh draws in the slots its morph targets move, for a tool that gave it a morph
// target. Out and the return as EnsureForMeshes.
int32 EnsureForMorphSlots(const USkeletalMesh* Mesh, bool bSave, FJsonObject& Out);

// The usage flags the material draws with, by the names set_material_usage takes (SkeletalMesh, Nanite, ...): a
// material's own, and an instance's as it holds them, its own from 5.8 and its base material's before.
TArray<FString> UsageNames(const UMaterialInterface* Material);

// Ensure for each of the Blueprint's run-time uses, and the instanced mesh usage for what its instanced components draw
// (EnsureForInstances); the owners that took a flag are saved when bSave. Out gets materialUsageSet and
// materialUsageMissing when there are any.
void EnsureRunTimeUses(const UBlueprint* Blueprint, bool bSave, FJsonObject& Out);

// Ensure for every material in the static meshes' slots, for a tool that hands them to a kind of drawing the editor
// never shows outside Play (the instances a Mass crowd is drawn with) or shows without saving what it set (instanced
// components, foliage). The owners that took the flag are saved when bSave. Out gets materialUsageSet and
// materialUsageMissing when there are any; the return is how many owners are still without the flag.
ENGINEWIRE_API int32 EnsureForMeshes(TConstArrayView<const UStaticMesh*> Meshes, EMaterialUsage Usage, bool bSave, FJsonObject& Out);

// The same for the materials themselves (a foliage type's overrides, a slot's override).
ENGINEWIRE_API int32 EnsureForMaterials(TConstArrayView<UMaterialInterface*> Materials, EMaterialUsage Usage, bool bSave, FJsonObject& Out);

// The instanced mesh usage for every material the instanced components draw (each slot's override, or the mesh's own):
// they draw only instanced, and the editor sets that flag as it draws them but never saves it. For a tool that gives a
// component instances, a mesh or a material, or packs a level into a Blueprint's instanced components. Out and the
// return as EnsureForMeshes.
ENGINEWIRE_API int32 EnsureForInstances(TConstArrayView<const UInstancedStaticMeshComponent*> Parts, bool bSave, FJsonObject& Out);

// EnsureForInstances for the instanced components a Blueprint makes: its construction script's and those on its class
// default object.
ENGINEWIRE_API int32 EnsureForBlueprintInstances(const UBlueprint* Blueprint, bool bSave, FJsonObject& Out);
}
