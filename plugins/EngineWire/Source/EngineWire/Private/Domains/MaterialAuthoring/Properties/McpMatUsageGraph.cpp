#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/StaticMesh.h"
#include "K2Node_CallFunction.h"

// Which usage a run-time material needs is the kind of component it goes on: the class of what the node's target pin
// is wired to (Get Mesh on a Character is a skeletal mesh component). A target typed only as a primitive or mesh
// component, or a material that arrives through a wire, cannot be told from the graph and is passed over.
namespace McpMaterialUsage
{
namespace
{
bool UsageFor(const UClass* Target, EMaterialUsage& Out)
{
    if (!Target)
    {
        return false;
    }
    Out = Target->IsChildOf(USkinnedMeshComponent::StaticClass())          ? MATUSAGE_SkeletalMesh
          : Target->IsChildOf(UInstancedStaticMeshComponent::StaticClass()) ? MATUSAGE_InstancedStaticMeshes
          : Target->IsChildOf(USplineMeshComponent::StaticClass())          ? MATUSAGE_SplineMesh
                                                                            : MATUSAGE_MAX;
    return Out != MATUSAGE_MAX;
}

const UClass* TargetClass(const UEdGraphPin* Self)
{
    const UEdGraphPin* From = Self && Self->LinkedTo.Num() == 1 ? Self->LinkedTo[0] : nullptr;
    return From ? Cast<UClass>(From->PinType.PinSubCategoryObject.Get()) : nullptr;
}
} // namespace

TArray<FRunTimeUse> RunTimeUses(const UBlueprint* Blueprint)
{
    TArray<FRunTimeUse> Out;
    TArray<UEdGraph*> Graphs;
    if (Blueprint)
    {
        Blueprint->GetAllGraphs(Graphs);
    }
    for (const UEdGraph* Graph : Graphs)
    {
        if (!Graph)
        {
            continue;
        }
        for (const UEdGraphNode* Node : Graph->Nodes)
        {
            const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
            const UFunction* Function = Call ? Call->GetTargetFunction() : nullptr;
            if (!Function || !Function->GetOwnerClass()->IsChildOf(UPrimitiveComponent::StaticClass()))
            {
                continue;
            }
            FRunTimeUse Use;
            for (const UEdGraphPin* Pin : Call->Pins)
            {
                UMaterialInterface* Given = Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() == 0 ? Cast<UMaterialInterface>(Pin->DefaultObject) : nullptr;
                Use.Material = Given ? Given : Use.Material;
            }
            if (Use.Material && UsageFor(TargetClass(Call->FindPin(UEdGraphSchema_K2::PN_Self)), Use.Usage))
            {
                Use.Node = Graph->GetName() + TEXT(".") + Node->GetNodeTitle(ENodeTitleType::MenuTitle).ToString();
                Out.Add(Use);
            }
        }
    }
    return Out;
}

namespace
{
void Record(const FEnsured& Ensured, bool bSave, TArray<FString>& Set, TArray<FString>& Missing)
{
    for (UMaterialInterface* Owner : Ensured.Set)
    {
        if (bSave)
        {
            SaveLoadedAssetThrottled(Owner);
        }
        Set.AddUnique(Owner->GetPathName());
    }
    for (const FString& Why : Ensured.Missing)
    {
        Missing.AddUnique(Why);
    }
}

void Write(const TArray<FString>& Set, const TArray<FString>& Missing, FJsonObject& Out)
{
    if (Set.Num() > 0)
    {
        Out.SetArrayField(TEXT("materialUsageSet"), McpHandlerUtils::ToJsonStringArray(Set));
    }
    if (Missing.Num() > 0)
    {
        Out.SetArrayField(TEXT("materialUsageMissing"), McpHandlerUtils::ToJsonStringArray(Missing));
    }
}
} // namespace

void EnsureRunTimeUses(const UBlueprint* Blueprint, bool bSave, FJsonObject& Out)
{
    TArray<FString> Set, Missing;
    for (const FRunTimeUse& Use : RunTimeUses(Blueprint))
    {
        Record(Ensure(MakeArrayView(&Use.Material, 1), Use.Usage), bSave, Set, Missing);
    }
    Write(Set, Missing, Out);
}

int32 EnsureForMeshes(TConstArrayView<const UStaticMesh*> Meshes, EMaterialUsage Usage, bool bSave, FJsonObject& Out)
{
    TArray<UMaterialInterface*> Materials;
    for (const UStaticMesh* Mesh : Meshes)
    {
        if (!Mesh)
        {
            continue;
        }
        for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
        {
            Materials.Add(Slot.MaterialInterface);
        }
    }
    TArray<FString> Set, Missing;
    Record(Ensure(Materials, Usage), bSave, Set, Missing);
    Write(Set, Missing, Out);
    return Missing.Num();
}
} // namespace McpMaterialUsage
