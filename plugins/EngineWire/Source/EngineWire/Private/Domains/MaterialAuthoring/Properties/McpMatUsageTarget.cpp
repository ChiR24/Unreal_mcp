#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Animation/MorphTarget.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SkeletalMesh.h"
#if __has_include("Engine/SkinnedAssetCommon.h") // FSkeletalMaterial on 5.1+; SkeletalMesh.h includes it only from 5.5
#include "Engine/SkinnedAssetCommon.h"
#endif
#include "Engine/StaticMesh.h"
#include "K2Node_VariableGet.h"
#include "Materials/Material.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "UObject/UnrealType.h"

// What a component needs of its materials beyond what its class says (McpMatUsage.h). A plain static mesh component
// draws with Nanite when its mesh has Nanite on, and a skeletal mesh component needs MorphTargets in the slots its
// mesh's morph targets move: both are read from the component itself, so a node's target has to be traced to one.
namespace McpMaterialUsage
{
const UActorComponent* TargetTemplate(const UBlueprint* Blueprint, const UEdGraphPin* Self)
{
    const UEdGraphPin* From = Self && Self->LinkedTo.Num() == 1 ? Self->LinkedTo[0] : nullptr;
    const UK2Node_VariableGet* Get = From ? Cast<UK2Node_VariableGet>(From->GetOwningNode()) : nullptr;
    const UClass* Class = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
    // Another object's variable of the same name is not this Blueprint's component.
    if (!Get || !Class || !Get->VariableReference.IsSelfContext())
    {
        return nullptr;
    }
    const FName Variable = Get->GetVarName();
    for (const UClass* At = Class; At; At = At->GetSuperClass())
    {
        const UBlueprintGeneratedClass* Generated = Cast<UBlueprintGeneratedClass>(At);
        const USimpleConstructionScript* Script = Generated ? Generated->SimpleConstructionScript.Get() : nullptr;
        if (const USCS_Node* Node = Script ? Script->FindSCSNode(Variable) : nullptr)
        {
            return Node->ComponentTemplate;
        }
    }
    const FObjectProperty* Property = FindFProperty<FObjectProperty>(Class, Variable);
    return Property ? Cast<UActorComponent>(Property->GetObjectPropertyValue_InContainer(Class->GetDefaultObject())) : nullptr;
}

bool DrawsNanite(const UActorComponent* Part, TConstArrayView<const UStaticMesh*> Given)
{
    const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Part);
    if (!Static)
    {
        return false;
    }
    const auto HasNanite = [](const UStaticMesh* Mesh) { return Mesh && MCP_STATIC_MESH_NANITE_ENABLED(Mesh); };
    return HasNanite(Static->GetStaticMesh()) || Given.ContainsByPredicate(HasNanite);
}

TSet<int32> MorphSlots(const USkeletalMesh* Mesh)
{
    TSet<int32> Slots;
    const FSkeletalMeshRenderData* Render = Mesh ? Mesh->GetResourceForRendering() : nullptr;
    if (!Render)
    {
        return Slots;
    }
    // As the engine pairs them: a morph target's model for a level of detail names sections of that level.
    for (const UMorphTarget* Target : Mesh->GetMorphTargets())
    {
        const int32 Levels = Target ? FMath::Min(Render->LODRenderData.Num(), Target->GetMorphLODModels().Num()) : 0;
        for (int32 Level = 0; Level < Levels; ++Level)
        {
            for (const int32 Section : Target->GetMorphLODModels()[Level].SectionIndices)
            {
                if (Render->LODRenderData[Level].RenderSections.IsValidIndex(Section))
                {
                    Slots.Add(Render->LODRenderData[Level].RenderSections[Section].MaterialIndex);
                }
            }
        }
    }
    return Slots;
}

bool MorphsSlot(const UActorComponent* Part, int32 Slot)
{
    const USkeletalMeshComponent* Skinned = Cast<USkeletalMeshComponent>(Part);
    const USkeletalMesh* Mesh = Skinned ? MCP_SKELETAL_MESH_ASSET(Skinned) : nullptr;
    const TSet<int32> Slots = MorphSlots(Mesh);
    return Slot == INDEX_NONE ? Slots.Num() > 0 : Slots.Contains(Slot);
}

TArray<FString> UsageNames(const UMaterialInterface* Material)
{
    TArray<FString> Names;
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
    for (int32 Usage = 0; Material && Usage < MATUSAGE_MAX; ++Usage)
    {
        if (Material->GetUsageByFlag(EMaterialUsage(Usage)))
        {
            Names.Add(UMaterialInterface::GetUsageName(EMaterialUsage(Usage)));
        }
    }
#else
    // Before 5.8 the flags are the base material's bUsedWith properties, whatever instance draws with them.
    const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;
    for (TFieldIterator<FBoolProperty> It(UMaterial::StaticClass()); Base && It; ++It)
    {
        if (It->GetName().StartsWith(TEXT("bUsedWith")) && It->GetPropertyValue_InContainer(Base))
        {
            Names.Add(It->GetName().Mid(9));
        }
    }
#endif
    return Names;
}

int32 EnsureForMorphSlots(const USkeletalMesh* Mesh, bool bSave, FJsonObject& Out)
{
    TArray<UMaterialInterface*> Moved;
    for (const int32 Slot : MorphSlots(Mesh))
    {
        if (Mesh->GetMaterials().IsValidIndex(Slot))
        {
            Moved.Add(Mesh->GetMaterials()[Slot].MaterialInterface);
        }
    }
    return EnsureForMaterials(Moved, MATUSAGE_MorphTargets, bSave, Out);
}
} // namespace McpMaterialUsage
