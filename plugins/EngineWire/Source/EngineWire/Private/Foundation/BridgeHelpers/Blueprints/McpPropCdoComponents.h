#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

#include "Engine/Blueprint.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"

class UActorComponent;
class UBlueprint;

namespace McpPropertyCdoComponents
{
// Visits Blueprint's SCS nodes, then each parent Blueprint's (bInherited true
// there); Visit returns false to stop the walk.
template <typename TVisitor>
void ForEachScsNode(UBlueprint* Blueprint, TVisitor&& Visit)
{
    for (UBlueprint* Bp = Blueprint; Bp != nullptr;)
    {
        if (Bp->SimpleConstructionScript)
        {
            for (USCS_Node* Node : Bp->SimpleConstructionScript->GetAllNodes())
            {
                if (Node && !Visit(Node, Bp != Blueprint))
                {
                    return;
                }
            }
        }
        Bp = UBlueprint::GetBlueprintFromClass(Bp->ParentClass);
    }
}

// The template a Blueprint's instances get for an SCS node: the nearest inherited-component override between
// Blueprint and the Blueprint that owns the node (a child Blueprint's edit of a parent's part), else the node's own.
// A listing that read the node's own template showed a child's restyled part as the parent still has it.
inline UActorComponent* EffectiveTemplate(UBlueprint* Blueprint, USCS_Node* Node, bool* bOutOverridden = nullptr)
{
    if (bOutOverridden)
    {
        *bOutOverridden = false;
    }
    for (UBlueprint* Bp = Blueprint; Bp != nullptr && Node != nullptr;)
    {
        if (Bp->SimpleConstructionScript && Bp->SimpleConstructionScript->GetAllNodes().Contains(Node))
        {
            break;
        }
        UInheritableComponentHandler* Handler = Bp->GetInheritableComponentHandler(false);
        if (UActorComponent* Override = Handler ? Handler->GetOverridenComponentTemplate(FComponentKey(Node)) : nullptr)
        {
            if (bOutOverridden)
            {
                *bOutOverridden = true;
            }
            return Override;
        }
        Bp = UBlueprint::GetBlueprintFromClass(Bp->ParentClass);
    }
    return Node ? Node->ComponentTemplate : nullptr;
}

TSharedPtr<FJsonObject> BuildComponentSummary(
    UActorComponent* Template,
    const FString& DisplayName,
    const FString& Source,
    bool bDetailed,
    const TArray<FName>& PropertyFilter);

TMap<FString, FString> BuildScsSourceMap(UBlueprint* Blueprint);

/**
 * Every name FindCdoComponent() would accept, in a stable order: native object
 * names, the UPROPERTY aliases that point at them (ACharacter's `Mesh`), and
 * SCS variable names from this Blueprint and its parents. Used to turn a bare
 * COMPONENT_NOT_FOUND into a one-round-trip fix.
 */
TArray<FString> CollectResolvableComponentNames(UBlueprint* Blueprint, UObject* CDO);

// The inherited-component override FindCdoComponent created for this call. A call that ends up not using it must
// Rollback(), or the child stops inheriting its parent's later edits to that component.
struct FCreatedInheritedOverride
{
    UInheritableComponentHandler* Handler = nullptr;
    FComponentKey Key;

    void Rollback()
    {
        if (Handler && Key.IsValid())
        {
            Handler->RemoveOverridenComponentTemplate(Key);
        }
        Handler = nullptr;
        Key = FComponentKey();
    }
};

UActorComponent* FindCdoComponent(
    UBlueprint* Blueprint,
    UObject* CDO,
    const FString& ComponentName,
    bool bCreateInheritedOverride,
    FCreatedInheritedOverride* OutCreated = nullptr,
    bool* bOutFoundComponent = nullptr);

// True when the active caller is held to paths and one of Copies, the live copies a write to a default or component
// template goes on to (placed actors and their components, a Blueprint made from this one), lies outside them. Such a
// write is refused before the template changes: the copy's step was undone but not the compile and save that kept the
// template's new value, and a copy written with no step kept the value, so another team's copy changed or stopped
// following the default. Copies in scratch or in Play are not counted.
bool ReachesOutsideCaller(const TArray<UObject*>& Copies);

// ReachesOutsideCaller for Blueprint's placed actors (in an editor world), for a write whose followers cannot be read
// before it is made (a component's values set after it is added and compiled): every placed copy has the component,
// and an unedited one follows each value the write sets.
bool PlacedOutsideCaller(const UBlueprint* Blueprint);

// The refusal (PATH_NOT_PERMITTED) for a write whose copies include the defaults of Blueprints made from this one
// (inspect set_property, a variable's default), naming nothing outside the caller's paths. Each write is refused with
// the text for what it counts, whatever it found, so the text says nothing of what lies outside.
extern const TCHAR* const OutsideCopiesRefusal;

// The refusal for a write that counts placed copies only (edit_scs, modify_scs, add_scs_component, edit_variable
// set_default).
extern const TCHAR* const OutsidePlacedCopiesRefusal;
}
