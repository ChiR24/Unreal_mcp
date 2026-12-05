// create_node kind CreateDelegate: a "Create Event" node, its OutputDelegate pin to be wired to a delegate input (an
// MQTT client's OnConnect, a timer's Event, a subscription's message handler). With memberClass, memberName and
// pinName naming a function's delegate parameter it also makes a custom event with that delegate's inputs and binds it,
// as the editor's "Create matching event" does ("$id_event" is the event); with memberName alone it binds a function or
// custom event this Blueprint already has. Without it nothing over MCP could hand a native function its callback:
// BindEvent binds only event dispatchers.
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviourNodes.h"

#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "K2Node_CreateDelegate.h"
#include "K2Node_CustomEvent.h"
#include "Kismet2/Kismet2NameValidators.h"

namespace McpBlueprintGraphHandlers
{
bool IsCreateDelegateKind(const FString& NodeType)
{
    return NodeType.Equals(TEXT("CreateDelegate"), ESearchCase::IgnoreCase) ||
           NodeType.Equals(TEXT("CreateEvent"), ESearchCase::IgnoreCase) ||
           NodeType.Equals(TEXT("K2Node_CreateDelegate"), ESearchCase::IgnoreCase);
}

namespace
{
// A function graph, a custom event, or a function of the class (the skeleton holds those added earlier this batch).
bool HasCallable(const UBlueprint* Blueprint, const FName Name)
{
    for (const UEdGraph* Graph : Blueprint->FunctionGraphs)
    {
        if (Graph && Graph->GetFName() == Name)
        {
            return true;
        }
    }
    for (const UClass* Class : {static_cast<const UClass*>(Blueprint->SkeletonGeneratedClass), static_cast<const UClass*>(Blueprint->GeneratedClass)})
    {
        if (Class && Class->FindFunctionByName(Name))
        {
            return true;
        }
    }
    return false;
}

// The delegate parameter PinName of MemberClass's function Member: what the matching event must take.
const UFunction* DelegateSignature(const FString& MemberClass, const FString& Member, const FString& PinName)
{
    const UClass* Owner = ResolveClassByName(MemberClass);
    const UFunction* Function = Owner ? Owner->FindFunctionByName(FName(*Member)) : nullptr;
    const FDelegateProperty* Parameter = Function ? FindFProperty<FDelegateProperty>(Function, FName(*PinName)) : nullptr;
    return Parameter ? Parameter->SignatureFunction : nullptr;
}
} // namespace

bool CreateDelegateNode(FActionContext& Context, float X, float Y)
{
    const FString Member = GetJsonStringField(Context.Payload, TEXT("memberName"));
    const FString MemberClass = McpGetFirstStringField(Context.Payload, {TEXT("memberClass"), TEXT("targetClass")});
    const FString PinName = GetJsonStringField(Context.Payload, TEXT("pinName"));
    const bool bMatching = !PinName.IsEmpty();
    const UFunction* Signature = bMatching ? DelegateSignature(MemberClass, Member, PinName) : nullptr;
    if (bMatching ? !Signature : (Member.IsEmpty() || !HasCallable(Context.Blueprint, FName(*Member))))
    {
        Context.SendError(bMatching ? FString::Printf(TEXT("CreateDelegate: '%s' is no delegate parameter of %s on '%s'."), *PinName, *Member, *MemberClass)
                                    : FString::Printf(TEXT("CreateDelegate needs memberName naming a function or custom event of this Blueprint "
                                                           "('%s' is not one), or memberClass, memberName and pinName naming a function's "
                                                           "delegate parameter to make a matching event for."), *Member),
                          TEXT("FUNCTION_NOT_FOUND"));
        return true;
    }
    if (bMatching && !Context.Blueprint->UbergraphPages.Contains(Context.TargetGraph))
    {
        Context.SendError(TEXT("A matching event lives in an event graph (EventGraph); a function graph cannot hold it."),
                          TEXT("EVENT_NOT_ALLOWED_IN_GRAPH"));
        return true;
    }
    UK2Node_CustomEvent* Event = nullptr;
    FString Bound = Member;
    if (bMatching)
    {
        Bound = McpGetFirstStringField(Context.Payload, {TEXT("eventName"), TEXT("customEventName")});
        Bound = Bound.IsEmpty() ? Member + TEXT("_") + PinName : Bound;
        if (FKismetNameValidator(Context.Blueprint).IsValid(Bound) != EValidatorResult::Ok)
        {
            Bound = FBlueprintEditorUtils::FindUniqueKismetName(Context.Blueprint, Bound).ToString();
        }
        Event = UK2Node_CustomEvent::CreateFromFunction(FVector2D(X, Y + 160.0f), Context.TargetGraph, Bound, Signature, /*bSelectNewNode=*/false);
        if (!Event)
        {
            Context.SendError(FString::Printf(TEXT("No custom event with the inputs of %s.%s could be made."), *Member, *PinName), TEXT("CREATE_FAILED"));
            return true;
        }
        // The event is a new function on the class: the skeleton must hold it before the node can name it.
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Context.Blueprint);
    }
    FGraphNodeCreator<UK2Node_CreateDelegate> Creator(*Context.TargetGraph);
    UK2Node_CreateDelegate* Node = Creator.CreateNode(false);
    // Kept while unconnected: the node checks the name against the signature once its OutputDelegate is wired, and the
    // compile checks it again.
    Node->SetFunction(FName(*Bound));
    Node->NodePosX = X;
    Node->NodePosY = Y;
    Creator.Finalize();
    TSharedPtr<FJsonObject> Extra = MakeShared<FJsonObject>();
    Extra->SetStringField(TEXT("nodeClass"), Node->GetClass()->GetName());
    Extra->SetStringField(TEXT("function"), Bound);
    if (Event)
    {
        Extra->SetStringField(TEXT("eventNodeGuid"), Event->NodeGuid.ToString());
        Extra->SetStringField(TEXT("eventName"), Bound);
    }
    Context.FinishCreatedNode(Node, X, Y, Extra);
    return true;
}

FString PrecheckCreateDelegate(const FActionContext& Context, const FString& Member, const FString& MemberClass, const FString& PinName,
                               const TSet<FName>& Declared, FString& OutCode)
{
    if (PinName.IsEmpty() ? (Declared.Contains(FName(*Member)) || HasCallable(Context.Blueprint, FName(*Member)))
                          : DelegateSignature(MemberClass, Member, PinName) != nullptr)
    {
        return FString();
    }
    OutCode = TEXT("FUNCTION_NOT_FOUND");
    return PinName.IsEmpty() ? FString::Printf(TEXT("CreateDelegate step: '%s' is no function or custom event of this Blueprint, and no "
                                                    "earlier step declares it."), *Member)
                             : FString::Printf(TEXT("CreateDelegate step: '%s' is no delegate parameter of %s on '%s'."), *PinName, *Member, *MemberClass);
}
} // namespace McpBlueprintGraphHandlers
