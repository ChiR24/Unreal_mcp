#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Materials/MaterialInterface.h"

// A material draws on a kind of mesh (skeletal, instanced, spline, ...) only with that usage flag. The editor sets a
// missing flag when it draws such a mesh outside Play, but never saves it, so a mesh a tool made looked right in the
// editor and drew the default material in Play and in a cooked game. A tool that gives a mesh its materials sets the
// flag itself (as set_material_usage does) and saves it with the mesh.
namespace McpMaterialUsage
{
struct FEnsured
{
    // Flag owners that took the flag now, or held it unsaved, and are not saved yet (the material, or before UE 5.8 an
    // instance's base).
    TArray<UMaterialInterface*> Set;
    // "<flag owner> (<usage>): why" for each owner left without the flag.
    TArray<FString> Missing;
};

// Gives every material's flag owner the usage. Engine content, a running Play session and an owner outside the paths
// of the caller whose request runs are left as they are and named in Missing, as is an owner the engine refuses (a domain that draws on no mesh, or Automatically Set Usage in
// Editor turned off on its base material).
FEnsured Ensure(TConstArrayView<UMaterialInterface*> Materials, EMaterialUsage Usage);

// Whether Owner holds the flag in memory while its asset file lacks it: the editor sets a missing flag while it draws
// outside Play and leaves it unsaved, so Ensure saves such an owner too (system_control validate_assets reads the same).
bool Pending(UMaterialInterface* Owner, EMaterialUsage Usage);

// A material a Blueprint gives a mesh component at run time (Set Material, Set Material By Name, Create Dynamic
// Material Instance: a component function with a material as the node's own value) is never drawn there by the editor
// outside Play, so nothing sets the usage that component's kind needs (McpMatUsageGraph.cpp).
struct FRunTimeUse
{
    UMaterialInterface* Material = nullptr;
    EMaterialUsage Usage = MATUSAGE_SkeletalMesh;
    FString Node;  // "<graph>.<node title>"
};
TArray<FRunTimeUse> RunTimeUses(const UBlueprint* Blueprint);

// Ensure for each of the Blueprint's run-time uses; the owners that took a flag are saved when bSave. Out gets
// materialUsageSet and materialUsageMissing when there are any.
void EnsureRunTimeUses(const UBlueprint* Blueprint, bool bSave, FJsonObject& Out);
}
