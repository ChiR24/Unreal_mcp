#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Property/McpPropCdoPropagation.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphUtilities.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UnrealType.h"

namespace McpBlueprintBehaviour::Detail
{
namespace
{
// Of a copy again a part of the Blueprint, saved and undone with it.
template <typename T>
T* PutBack(T* Copy, UObject* Outer, FName Name)
{
    FObjectDuplicationParameters Params(Copy, Outer);
    Params.DestName = Name;
    Params.FlagMask &= ~RF_Transient;
    Params.ApplyFlags |= RF_Transactional;
    return Cast<T>(StaticDuplicateObjectEx(Params));
}
} // namespace

// A compile can discard undo. Copy the editable graphs before a replacement removes anything.
void KeepGraphs(UBlueprint* BP, FSnapshot& Before)
{
    for (UEdGraph* Graph : Before.Graphs) {
        if (!Graph || (!BP->FunctionGraphs.Contains(Graph) && !BP->UbergraphPages.Contains(Graph))) continue;
        // The engine's own copy, its nodes transient: any other call node looks, while it is copied, for the Blueprint it
        // stands in, and in the transient package there is none (an access violation).
        UEdGraph* Copy = FEdGraphUtilities::CloneGraph(Graph, nullptr);
        if (!Copy) { Before.bRecoveryReady = false; return; }
        Copy->ClearFlags(RF_Standalone | RF_Public);
        Before.Copies.Add(FSnapshot::FGraphCopy{Graph, Graph->GetFName(), MakeShared<TStrongObjectPtr<UEdGraph>>(Copy), BP->FunctionGraphs.Contains(Graph)});
    }
}

void ReinstateGraphs(UBlueprint* BP, const FSnapshot& Before)
{
    for (const auto& Saved : Before.Copies) {
        UEdGraph* Original = Saved.Original.Get();
        UEdGraph* Copy = Saved.Copy->Get();
        if (!Copy) continue;
        if (Saved.bFunction && (!Original || !BP->FunctionGraphs.Contains(Original))) {
            if (FindObject<UObject>(BP, *Saved.Name.ToString())) continue;
            if (UEdGraph* Restored = PutBack(Copy, BP, Saved.Name)) {
                BP->FunctionGraphs.Add(Restored);
            }
            continue;
        }
        if (!Original || Original->GetOuter() != BP) continue;
        for (UEdGraphNode* Old : Copy->Nodes) {
            if (!Old || !Before.NodeGuids.Contains(Old->NodeGuid) || FBlueprintEditorUtils::GetNodeByGUID(BP, Old->NodeGuid)) continue;
            UEdGraphNode* Node = PutBack(Old, Original, MakeUniqueObjectName(Original, Old->GetClass()));
            if (!Node) continue;
            Node->NodeGuid = Old->NodeGuid;
            Original->AddNode(Node, false, false);
        }
    }
}

// Reacquire properties and instances by identity after reinstancing: an FProperty cannot survive the compile.
void KeepDefaults(UBlueprint* BP, FName Name, const FSnapshot& Before)
{
    UObject* CDO = BP->GeneratedClass ? BP->GeneratedClass->GetDefaultObject() : nullptr;
    if (!CDO) return;
    // The class first, as it is put back first: a placed copy put back is constructed again, and takes from its class what
    // a copy may not set of its own.
    TArray<UObject*> Objects{CDO};
    Objects.Append(McpPropertyCdoPropagation::CollectFollowers(CDO, Name.ToString()));
    for (UObject* Object : Objects) {
        const FString Path = Object->GetPathName();
        if (Before.Defaults.ContainsByPredicate([&](const auto& Row) { return Row.Path == Path && Row.Name == Name; })) continue;
        FProperty* Prop = Object->GetClass()->FindPropertyByName(Name);
        if (!Prop) continue;
        FString Text;
        MCP_PROPERTY_EXPORT_TEXT(Prop, Text, Prop->ContainerPtrToValuePtr<void>(Object), nullptr, Object, PPF_None);
        Before.Defaults.Add(FSnapshot::FDefault{Path, Name, Text});
    }
}

bool RestoreDefaults(const FSnapshot& Before)
{
    bool bComplete = Before.bRecoveryReady;
    for (const auto& Row : Before.Defaults) {
        UObject* Object = FindObject<UObject>(nullptr, *Row.Path);
        FProperty* Prop = IsValid(Object) ? Object->GetClass()->FindPropertyByName(Row.Name) : nullptr;
        if (!Prop) { bComplete = false; continue; }
        FString Text;
        MCP_PROPERTY_EXPORT_TEXT(Prop, Text, Prop->ContainerPtrToValuePtr<void>(Object), nullptr, Object, PPF_None);
        if (Text == Row.Text) continue;
        Object->Modify();
        if (!MCP_PROPERTY_IMPORT_TEXT_IN_CONTAINER(Prop, *Row.Text, Object, Object, PPF_None)) { bComplete = false; continue; }
        Object->PostEditChange();
        // The compile before this listed what a new copy takes of the class defaults as they were then.
        UBlueprintGeneratedClass* const Class = Object->HasAnyFlags(RF_ClassDefaultObject) ? Cast<UBlueprintGeneratedClass>(Object->GetClass()) : nullptr;
        if (Class) Class->UpdateCustomPropertyListForPostConstruction();
        Text.Reset();
        MCP_PROPERTY_EXPORT_TEXT(Prop, Text, Prop->ContainerPtrToValuePtr<void>(Object), nullptr, Object, PPF_None);
        bComplete &= Text == Row.Text;
    }
    return bComplete;
}
} // namespace McpBlueprintBehaviour::Detail
