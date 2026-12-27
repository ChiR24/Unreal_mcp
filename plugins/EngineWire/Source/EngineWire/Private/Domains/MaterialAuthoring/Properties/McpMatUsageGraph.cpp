#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

// Which usage a run-time material needs is the kind of component it goes on: the class of what the node's target pin
// is wired to (Get Mesh on a Character is a skeletal mesh component), and for a Get of one of the Blueprint's own
// components what that component adds (Nanite, MorphTargets: McpMatUsageTarget.cpp). A target typed only as a
// primitive or mesh component, or a material that arrives through a wire, cannot be told from the graph and is passed
// over.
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

// Every call of a primitive component's function in the Blueprint's graphs, with the graph it is in.
void ForEachPartCall(const UBlueprint* Blueprint, TFunctionRef<void(const UEdGraph&, const UK2Node_CallFunction&)> Visit)
{
    TArray<UEdGraph*> Graphs;
    if (Blueprint)
    {
        Blueprint->GetAllGraphs(Graphs);
    }
    for (const UEdGraph* Graph : Graphs)
    {
        for (int32 Index = 0; Graph && Index < Graph->Nodes.Num(); ++Index)
        {
            const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Graph->Nodes[Index]);
            const UFunction* Function = Call ? Call->GetTargetFunction() : nullptr;
            if (Function && Function->GetOwnerClass()->IsChildOf(UPrimitiveComponent::StaticClass()))
            {
                Visit(*Graph, *Call);
            }
        }
    }
}

// The asset a node holds as its own value: an input pin nothing is wired to (the last such pin's, when several do).
template <typename AssetType>
AssetType* Held(const UK2Node_CallFunction& Call)
{
    AssetType* Found = nullptr;
    for (const UEdGraphPin* Pin : Call.Pins)
    {
        AssetType* Given = Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() == 0 ? Cast<AssetType>(Pin->DefaultObject) : nullptr;
        Found = Given ? Given : Found;
    }
    return Found;
}

// The slot a node names as its own value (Element Index; an empty one is 0), or INDEX_NONE when it is wired or the
// slot is named another way.
int32 SlotOf(const UK2Node_CallFunction& Call)
{
    const UEdGraphPin* Pin = Call.FindPin(TEXT("ElementIndex"));
    return Pin && Pin->LinkedTo.Num() == 0 ? FCString::Atoi(*Pin->DefaultValue) : INDEX_NONE;
}
} // namespace

TArray<FRunTimeUse> RunTimeUses(const UBlueprint* Blueprint)
{
    // The static meshes a component is handed at run time (a Set Static Mesh node's own value), by its template.
    TMultiMap<const UActorComponent*, const UStaticMesh*> Handed;
    ForEachPartCall(Blueprint, [&](const UEdGraph&, const UK2Node_CallFunction& Call)
    {
        const UStaticMesh* Mesh = Held<UStaticMesh>(Call);
        if (const UActorComponent* Part = Mesh ? TargetTemplate(Blueprint, Call.FindPin(UEdGraphSchema_K2::PN_Self)) : nullptr)
        {
            Handed.Add(Part, Mesh);
        }
    });
    TArray<FRunTimeUse> Out;
    ForEachPartCall(Blueprint, [&](const UEdGraph& Graph, const UK2Node_CallFunction& Call)
    {
        FRunTimeUse Use;
        Use.Material = Held<UMaterialInterface>(Call);
        if (!Use.Material)
        {
            return;
        }
        const UEdGraphPin* Self = Call.FindPin(UEdGraphSchema_K2::PN_Self);
        Use.Node = Graph.GetName() + TEXT(".") + Call.GetNodeTitle(ENodeTitleType::MenuTitle).ToString();
        if (UsageFor(TargetClass(Self), Use.Usage))
        {
            Out.Add(Use);
        }
        // What the component itself adds to its class: read from the template the target is a Get of.
        const UActorComponent* Part = TargetTemplate(Blueprint, Self);
        TArray<const UStaticMesh*> Meshes;
        Handed.MultiFind(Part, Meshes);
        if (DrawsNanite(Part, Meshes))
        {
            Use.Usage = MATUSAGE_Nanite;
            Out.Add(Use);
        }
        if (MorphsSlot(Part, SlotOf(Call)))
        {
            Use.Usage = MATUSAGE_MorphTargets;
            Out.Add(Use);
        }
    });
    return Out;
}

UMaterialInterface* FlagOwner(UMaterialInterface* Material, EMaterialUsage Usage)
{
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
    UMaterialInterface* Owner = Material;
    for (const UMaterialInstance* Link = Cast<UMaterialInstance>(Owner); Link && Link->Parent && !Link->bHasStaticPermutationResource;
         Link = Cast<UMaterialInstance>(Owner))
    {
        Owner = Link->Parent;
    }
    if (Owner == Material || Owner->GetUsageByFlag(Usage))
    {
        return Owner;
    }
    // ponytail: a fixed number; how many more colours will ask is not known here.
    constexpr int32 MostAgain = 8;
    int32 Again = 0;
    for (TObjectIterator<UMaterialInstance> It; It; ++It)
    {
        const UMaterialInstance* Link = It->bHasStaticPermutationResource && !It->GetUsageByFlag(Usage) ? *It : nullptr;
        while (Link && Link->Parent != Owner)
        {
            Link = Cast<UMaterialInstance>(Link->Parent);
        }
        Again += Link ? 1 : 0;
    }
    const bool bMayChange = !McpSafeOperations::IsEngineContentPackage(Owner->GetOutermost()->GetName()) && McpCapabilityPrincipal::ActiveRequestPermitsObject(Owner);
    return bMayChange && Again <= MostAgain ? Owner : Material;
#else
    (void)Usage;
    return Material->GetMaterial();
#endif
}

bool SaveOwner(UMaterialInterface* Owner)
{
    Owner->MarkPackageDirty();
    return SaveLoadedAssetThrottled(Owner);
}

namespace
{
// An owner whose asset could not be saved holds the flag in memory only, so it is named with those left without it.
void Record(const FEnsured& Ensured, bool bSave, TArray<FString>& Set, TArray<FString>& Missing)
{
    for (UMaterialInterface* Owner : Ensured.Set)
    {
        if (bSave && !SaveOwner(Owner))
        {
            Missing.AddUnique(FString::Printf(TEXT("%s (%s): set in memory only, its asset could not be saved"), *Owner->GetPathName(), *Ensured.Usage));
            continue;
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

// What the components draw: each slot's override, or the mesh's own material.
TArray<UMaterialInterface*> DrawnBy(TConstArrayView<const UInstancedStaticMeshComponent*> Parts)
{
    TArray<UMaterialInterface*> Materials;
    for (const UInstancedStaticMeshComponent* Part : Parts)
    {
        for (int32 Slot = 0; Part && Slot < Part->GetNumMaterials(); ++Slot)
        {
            Materials.Add(Part->GetMaterial(Slot));
        }
    }
    return Materials;
}

TArray<const UInstancedStaticMeshComponent*> InstancedParts(const UBlueprint* Blueprint)
{
    TArray<const UInstancedStaticMeshComponent*> Parts;
    if (const AActor* Defaults = Blueprint && Blueprint->GeneratedClass ? Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr)
    {
        TInlineComponentArray<UInstancedStaticMeshComponent*> Native(Defaults);
        for (const UInstancedStaticMeshComponent* Part : Native)
        {
            Parts.Add(Part);
        }
    }
    if (const USimpleConstructionScript* Script = Blueprint ? Blueprint->SimpleConstructionScript : nullptr)
    {
        for (const USCS_Node* Node : Script->GetAllNodes())
        {
            if (const UInstancedStaticMeshComponent* Part = Node ? Cast<UInstancedStaticMeshComponent>(Node->ComponentTemplate) : nullptr)
            {
                Parts.Add(Part);
            }
        }
    }
    return Parts;
}
} // namespace

void EnsureRunTimeUses(const UBlueprint* Blueprint, bool bSave, FJsonObject& Out)
{
    TArray<FString> Set, Missing;
    for (const FRunTimeUse& Use : RunTimeUses(Blueprint))
    {
        Record(Ensure(MakeArrayView(&Use.Material, 1), Use.Usage), bSave, Set, Missing);
    }
    // An instanced component draws only instanced, whatever gives it its instances (this graph, the level, a construction
    // script).
    Record(Ensure(DrawnBy(InstancedParts(Blueprint)), MATUSAGE_InstancedStaticMeshes), bSave, Set, Missing);
    Write(Set, Missing, Out);
}

int32 EnsureForMaterials(TConstArrayView<UMaterialInterface*> Materials, EMaterialUsage Usage, bool bSave, FJsonObject& Out)
{
    TArray<FString> Set, Missing;
    Record(Ensure(Materials, Usage), bSave, Set, Missing);
    Write(Set, Missing, Out);
    return Missing.Num();
}

int32 EnsureForInstances(TConstArrayView<const UInstancedStaticMeshComponent*> Parts, bool bSave, FJsonObject& Out)
{
    return EnsureForMaterials(DrawnBy(Parts), MATUSAGE_InstancedStaticMeshes, bSave, Out);
}

int32 EnsureForBlueprintInstances(const UBlueprint* Blueprint, bool bSave, FJsonObject& Out)
{
    return EnsureForInstances(InstancedParts(Blueprint), bSave, Out);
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
    return EnsureForMaterials(Materials, Usage, bSave, Out);
}
} // namespace McpMaterialUsage
