#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#include "Components/Widget.h"
#include "Editor.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"

namespace McpBlueprintGraphHandlers
{
// edit_graph's own contract offers GetVariable, and add_node took it, while
// create_node and build_graph answered NODE_TYPE_NOT_FOUND for it.
bool ParseVariableNodeType(const FString& NodeType, bool& bOutIsSet)
{
    FString Type = NodeType;
    Type.RemoveFromStart(TEXT("K2Node_"), ESearchCase::IgnoreCase);
    bOutIsSet = Type.Equals(TEXT("VariableSet"), ESearchCase::IgnoreCase) ||
                Type.Equals(TEXT("SetVariable"), ESearchCase::IgnoreCase);
    return bOutIsSet || Type.Equals(TEXT("VariableGet"), ESearchCase::IgnoreCase) ||
           Type.Equals(TEXT("GetVariable"), ESearchCase::IgnoreCase);
}

UClass* ResolveMemberClass(const FString& MemberClassName)
{
    // A Blueprint asset path (/Game/UI/WBP_Pop) names its generated class.
    return ResolveClassByName(MemberClassName);
}

FProperty* ResolveVariableMember(UBlueprint* Blueprint, FName VariableName, const FString& MemberClassName,
                                 UClass*& OutOwner, bool& bOutOwnVariable)
{
    OutOwner = nullptr;
    bOutOwnVariable = false;
    if (!MemberClassName.IsEmpty())
    {
        OutOwner = ResolveMemberClass(MemberClassName);
        return OutOwner ? OutOwner->FindPropertyByName(VariableName) : nullptr;
    }
    for (const FBPVariableDescription& Variable : Blueprint->NewVariables)
    {
        if (Variable.VarName == VariableName)
        {
            bOutOwnVariable = true;
            OutOwner = Blueprint->GeneratedClass;
            return nullptr;
        }
    }
    // The skeleton class already has a component added since the last compile; the parent class stands in for a
    // Blueprint never compiled. add_node searched these three, create_node only the first.
    const TArray<UClass*> Classes = {Blueprint->GeneratedClass, Blueprint->SkeletonGeneratedClass, Blueprint->ParentClass};
    for (UClass* Class : Classes)
    {
        if (FProperty* Property = Class ? Class->FindPropertyByName(VariableName) : nullptr)
        {
            OutOwner = Property->GetOwnerClass();
            return Property;
        }
    }
    return nullptr;
}

void SetVariableReference(UK2Node_Variable& Node, UBlueprint* Blueprint, FProperty* Property, UClass* Owner,
                          bool bOwnVariable, FName VariableName, bool bExternalMember)
{
    const UClass* Generated = Blueprint->GeneratedClass;
    const UClass* Skeleton = Blueprint->SkeletonGeneratedClass;
    if (!(bExternalMember && Property) &&
        (bOwnVariable || (Generated && Generated->IsChildOf(Owner)) || (Skeleton && Skeleton->IsChildOf(Owner))))
    {
        Node.VariableReference.SetSelfMember(VariableName);
    }
    else
    {
        Node.VariableReference.SetFromField<FProperty>(Property, false, Owner);
    }
}

FString DescribeVariableAccess(const UBlueprint* Blueprint, const FProperty* Property, bool bWrite)
{
    // The compiler's own checks, so the node is refused here instead of breaking the next compile.
    using FUtils = FBlueprintEditorUtils;
    if (!Property)
    {
        return FString();
    }
    const FString Member = GetNameSafe(Property->GetOwnerClass()) + TEXT(".") + Property->GetName();
    const FString HiddenReason = Member + TEXT(" is not Blueprint-visible, so no graph can read or write it.");
    const FString PrivateReason = Member + TEXT(" is private to the Blueprint that declares it.");
    if (bWrite)
    {
        switch (FUtils::IsPropertyWritableInBlueprint(Blueprint, Property))
        {
        case FUtils::EPropertyWritableState::NotBlueprintVisible: return HiddenReason;
        case FUtils::EPropertyWritableState::Private: return PrivateReason;
        case FUtils::EPropertyWritableState::BlueprintReadOnly:
            return Member + TEXT(" is read-only in Blueprints: read it with a VariableGet node.");
        default: return FString();
        }
    }
    switch (FUtils::IsPropertyReadableInBlueprint(Blueprint, Property))
    {
    case FUtils::EPropertyReadableState::NotBlueprintVisible: return HiddenReason;
    case FUtils::EPropertyReadableState::Private: return PrivateReason;
    default: return FString();
    }
}

// Graph's function entry's local variable Name, or null (an event graph has none).
const FBPVariableDescription* FindLocalVariable(const UEdGraph* Graph, FName Name)
{
    for (const UEdGraphNode* Node : Graph ? Graph->Nodes : TArray<UEdGraphNode*>())
    {
        if (const UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node))
        {
            return Entry->LocalVariables.FindByPredicate([Name](const FBPVariableDescription& V) { return V.VarName == Name; });
        }
    }
    return nullptr;
}

bool HasLocalVariable(const UBlueprint* Blueprint, FName Name)
{
    for (const UEdGraph* Graph : Blueprint ? Blueprint->FunctionGraphs : TArray<TObjectPtr<UEdGraph>>())
    {
        if (FindLocalVariable(Graph, Name))
        {
            return true;
        }
    }
    return false;
}

void AddDeclaredLocalVariables(const FJsonObject& Step, TSet<FName>& Declared)
{
    const TArray<TSharedPtr<FJsonValue>>* Locals = nullptr;
    for (int32 L = 0; Step.TryGetArrayField(TEXT("localVariables"), Locals) && L < Locals->Num(); ++L)
    {
        if ((*Locals)[L].IsValid() && (*Locals)[L]->Type == EJson::Object)
        {
            Declared.Add(FName(*GetJsonStringField((*Locals)[L]->AsObject(), TEXT("name"))));
        }
    }
}

bool TryCreateVariableNode(
    FActionContext& Context,
    const FString& NodeType,
    float X,
    float Y)
{
    bool bIsSet = false;
    if (!ParseVariableNodeType(NodeType, bIsSet))
    {
        return false;
    }

    // blueprint.create_node publishes the variable's name as `memberName` and
    // closes the schema (additionalProperties:false), so `variableName` cannot
    // reach this handler through the gateway. Reading only `variableName` meant
    // the name always arrived empty and every VariableGet/VariableSet failed
    // with VARIABLE_NOT_FOUND for a variable that exists — while the sibling
    // `memberClass` resolved correctly, which is what made the bug look like a
    // lookup failure rather than a dropped parameter. Consequence: no Blueprint
    // graph could read or write a variable at all. `variableName` is retained as
    // the legacy WebSocket spelling.
    FString VariableName;
    if (!Context.Payload->TryGetStringField(TEXT("memberName"), VariableName) ||
        VariableName.IsEmpty())
    {
        Context.Payload->TryGetStringField(
            TEXT("variableName"),
            VariableName);
    }
    const FName VariableFName(*VariableName);

    FString MemberClassName;
    Context.Payload->TryGetStringField(
        TEXT("memberClass"),
        MemberClassName);

    // A local variable of the function the node goes into, by the scope the editor gives it (the graph's name).
    if (MemberClassName.IsEmpty())
    {
        if (const FBPVariableDescription* Local = FindLocalVariable(Context.TargetGraph, VariableFName))
        {
            const auto Make = [&](auto& Creator)
            {
                auto* Node = Creator.CreateNode(false);
                Node->VariableReference.SetLocalMember(VariableFName, Context.TargetGraph->GetName(), Local->VarGuid);
                Context.FinalizeNode(Creator, Node, X, Y);
            };
            if (bIsSet)
            {
                FGraphNodeCreator<UK2Node_VariableSet> Creator(*Context.TargetGraph);
                Make(Creator);
            }
            else
            {
                FGraphNodeCreator<UK2Node_VariableGet> Creator(*Context.TargetGraph);
                Make(Creator);
            }
            return true;
        }
    }

    UClass* ResolvedOwnerClass = nullptr;
    bool bFoundAsBlueprintVariable = false;
    FProperty* FoundProperty = ResolveVariableMember(Context.Blueprint, VariableFName, MemberClassName,
                                                     ResolvedOwnerClass, bFoundAsBlueprintVariable);

    // A widget in a Widget Blueprint's tree is a graph variable once it is flagged "Is Variable" AND the
    // Blueprint has been compiled since: the generated class only gains its property then. The widget
    // handlers flag every widget they add, rename or copy, but a widget flagged some other way may still be
    // uncompiled, so compile once and look again, unless Play-In-Editor runs (a compile then reinstances the
    // live widget).
    UObject* WidgetTree = FindObject<UObject>(Context.Blueprint, TEXT("WidgetTree"));
    const UWidget* TreeWidget = WidgetTree && MemberClassName.IsEmpty()
        ? Cast<UWidget>(FindObject<UObject>(WidgetTree, *VariableName)) : nullptr;
    bool bCompiledHere = false;
    if (!FoundProperty && !bFoundAsBlueprintVariable && TreeWidget && TreeWidget->bIsVariable &&
        !(McpHandlerUtils::IsPlaySessionRunning()))
    {
        McpSafeCompileBlueprint(Context.Blueprint);
        bCompiledHere = true;
        FoundProperty = Context.Blueprint->GeneratedClass
            ? Context.Blueprint->GeneratedClass->FindPropertyByName(VariableFName) : nullptr;
        if (FoundProperty)
        {
            ResolvedOwnerClass = FoundProperty->GetOwnerClass();
        }
    }

    if (!FoundProperty && !bFoundAsBlueprintVariable)
    {
        // The bare not-found left callers hunting for a widget that plainly exists, so name which of the two
        // reasons it is: the flag is false, or the flag is set and the generated class is stale.
        FString Reason;
        if (TreeWidget && TreeWidget->bIsVariable)
        {
            Reason = FString::Printf(
                TEXT("'%s' is marked as a variable in this Widget Blueprint's tree, but its generated class has no property for it %s"),
                *VariableName,
                bCompiledHere
                    ? TEXT("even after a compile: manage_blueprint compile reports what stops it.")
                    : TEXT("because the Widget Blueprint has not been compiled since the widget was added or renamed, and Play-In-Editor is running ")
                      TEXT("(a compile would reinstance the live widget). Stop play, compile the Widget Blueprint (manage_blueprint compile), then retry."));
        }
        else if (TreeWidget)
        {
            Reason = FString::Printf(
                TEXT("'%s' is a widget in this Widget Blueprint's tree but is not marked as a variable. Set "
                     "bIsVariable true on %s:WidgetTree.%s (inspect set_property), compile the Widget "
                     "Blueprint, then retry."),
                *VariableName, *Context.Blueprint->GetPathName(), *VariableName);
        }
        else
        {
            // A small model asked an ability for CharacterMovement: say how another class's member is read.
            Reason = FString::Printf(
                TEXT("Variable '%s' not found in Blueprint or any parent class (memberClass='%s'). A member of another "
                     "class is read with memberClass naming the class that declares it (for a Character's movement "
                     "component, /Script/Engine.Character), its Target pin wired to an object of that class (from a "
                     "Cast)."),
                *VariableName, *MemberClassName);
        }
        Context.SendError(Reason, TEXT("VARIABLE_NOT_FOUND"));
        return true;
    }
    const FString Access = DescribeVariableAccess(Context.Blueprint, FoundProperty, bIsSet);
    if (!Access.IsEmpty())
    {
        Context.SendError(Access, TEXT("VARIABLE_NOT_ACCESSIBLE"));
        return true;
    }

    if (bIsSet)
    {
        FGraphNodeCreator<UK2Node_VariableSet> NodeCreator(
            *Context.TargetGraph);
        UK2Node_VariableSet* Node = NodeCreator.CreateNode(false);
        SetVariableReference(*Node, Context.Blueprint, FoundProperty, ResolvedOwnerClass,
                             bFoundAsBlueprintVariable, VariableFName, Context.bExternalVariableMember && !MemberClassName.IsEmpty());
        Context.FinalizeNode(NodeCreator, Node, X, Y);
        return true;
    }

    FGraphNodeCreator<UK2Node_VariableGet> NodeCreator(
        *Context.TargetGraph);
    UK2Node_VariableGet* Node = NodeCreator.CreateNode(false);
    SetVariableReference(*Node, Context.Blueprint, FoundProperty, ResolvedOwnerClass,
                         bFoundAsBlueprintVariable, VariableFName, Context.bExternalVariableMember && !MemberClassName.IsEmpty());
    Context.FinalizeNode(NodeCreator, Node, X, Y);
    return true;
}
}
