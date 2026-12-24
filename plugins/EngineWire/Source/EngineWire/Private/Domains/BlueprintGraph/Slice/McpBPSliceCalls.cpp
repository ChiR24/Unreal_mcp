// manage_blueprint slice_function: every call of one Blueprint function or custom event across the project's
// Blueprints, each with the events that reach it and the Branches it sits behind (the variable slice's rows), and
// whether nothing in scope calls it. An event the engine, a timer or a bound dispatcher fires is no call here.

#include "Domains/BlueprintGraph/Slice/McpBPSlice.h"

#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "Domains/BlueprintGraph/Slice/McpBPSliceWriters.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "K2Node_BaseMCDelegate.h"
#include "K2Node_CallFunction.h"

namespace McpBPSlice
{
FCallSlice SliceCalls(UBlueprint* Owner, FName Function, FScope& Scope)
{
    using namespace McpBPSliceDetail;
    FCallSlice Out;
    const UClass* Class = Owner->SkeletonGeneratedClass ? Owner->SkeletonGeneratedClass : Owner->GeneratedClass;
    // An event dispatcher by its name: its Calls (broadcasts) are the callers, its Binds and Assigns the binders.
    Out.bDispatcher = Class && FindFProperty<FMulticastDelegateProperty>(Class, Function) != nullptr;
    if (Function.IsNone() || !Class || (!Out.bDispatcher && !Class->FindFunctionByName(Function)))
    {
        TArray<FString> Names;
        for (TFieldIterator<UFunction> It(Class, EFieldIteratorFlags::ExcludeSuper); It && Names.Num() < 40; ++It)
        {
            if (!It->GetName().StartsWith(TEXT("ExecuteUbergraph"))) Names.Add(It->GetName());
        }
        for (TFieldIterator<FMulticastDelegateProperty> It(Class, EFieldIteratorFlags::ExcludeSuper); It && Names.Num() < 40; ++It)
        {
            Names.Add(It->GetName() + TEXT(" (dispatcher)"));
        }
        // Set Health and Get Health are the editor's names for the nodes of the variable Health.
        const FString Asked = Function.ToString(), Variable = Asked.Mid(3);
        if (Class && (Asked.StartsWith(TEXT("Set")) || Asked.StartsWith(TEXT("Get"))) && FindFProperty<FProperty>(Class, *Variable))
        {
            Out.Error = FString::Printf(TEXT("%s is no function: %s is a variable of %s, and slice_variable lists what writes and reads it."), *Asked, *Variable, *Owner->GetName());
            return Out;
        }
        Out.Error = FString::Printf(TEXT("%s has no function, custom event or dispatcher '%s'. Its own: %s."), *Owner->GetName(),
                                    *Asked, Names.Num() ? *FString::Join(Names, TEXT(", ")) : TEXT("none"));
        return Out;
    }
    TArray<FFoundNode> Callers, Binders;
    for (const UBlueprint* Blueprint : Scope.Of(Owner, Function))
    {
        TArray<UEdGraph*> Graphs;
        Blueprint->GetAllGraphs(Graphs);
        for (const UEdGraph* Graph : Graphs)
        {
            if (!Graph) continue;
            for (const UEdGraphNode* Node : Graph->Nodes)
            {
                const UK2Node_BaseMCDelegate* Delegate = Out.bDispatcher ? Cast<UK2Node_BaseMCDelegate>(Node) : nullptr;
                if (Delegate && Delegate->GetPropertyName() == Function &&
                    CanMean(Delegate->DelegateReference.GetMemberParentClass(Delegate->GetBlueprintClassFromNode()), Owner))
                {
                    const bool bCall = Node->GetClass()->GetName() == TEXT("K2Node_CallDelegate"); // a Bind or Assign otherwise
                    if (++(bCall ? Out.Count : Out.BinderCount) <= MaxRows)
                    {
                        (bCall ? Callers : Binders).Emplace(Blueprint, Node);
                    }
                    continue;
                }
                const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
                if (!Call || Call->FunctionReference.GetMemberName() != Function ||
                    !CanMean(Call->FunctionReference.GetMemberParentClass(Call->GetBlueprintClassFromNode()), Owner))
                {
                    continue;
                }
                if (++Out.Count <= MaxRows) Callers.Emplace(Blueprint, Call);
            }
        }
    }
    Out.Callers = WriterRows(Callers, Scope);
    Out.Binders = WriterRows(Binders, Scope);
    return Out;
}

bool HandleSliceFunction(const McpBlueprintGraphHandlers::FActionContext& Context)
{
    UBlueprint* Owner = Context.Blueprint;
    const FName Function(*GetJsonStringField(Context.Payload, TEXT("function")));
    const FNormalizedAssetPath Folder = NormalizeAssetPath(GetJsonStringField(Context.Payload, TEXT("scope"), TEXT("/Game")));
    if (!Folder.bIsValid)
    {
        Context.SendError(Folder.ErrorMessage, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    FScope Scope(Folder.Path, FMath::Clamp(GetJsonIntField(Context.Payload, TEXT("maxBlueprints"), 200), 1, 1000));
    const FCallSlice Calls = SliceCalls(Owner, Function, Scope);
    if (!Calls.Error.IsEmpty())
    {
        Context.SendError(Calls.Error, TEXT("FUNCTION_NOT_FOUND"));
        return true;
    }
    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetStringField(TEXT("function"), Function.ToString());
    Result->SetArrayField(TEXT("callers"), Calls.Callers);
    Result->SetNumberField(TEXT("callerCount"), Calls.Count);
    if (Calls.bDispatcher)
    {
        Result->SetStringField(TEXT("kind"), TEXT("dispatcher"));
        Result->SetArrayField(TEXT("binders"), Calls.Binders);
        Result->SetNumberField(TEXT("binderCount"), Calls.BinderCount);
    }
    Scope.Describe(Folder.Path, *Result);
    if (Calls.Count == 0) Result->SetBoolField(TEXT("uncalled"), true);
    Context.NameBlueprint(Result, false);
    const UClass* InCode = DeclaredInCode(Owner, Function);
    Context.SendResponse(FString::Printf(TEXT("%s.%s: %d call(s)%s in %d Blueprint(s) under %s.%s%s%s"), *Owner->GetName(),
        *Function.ToString(), Calls.Count, Calls.bDispatcher ? *FString::Printf(TEXT(" (broadcasts) and %d bind(s)"), Calls.BinderCount) : TEXT(""),
        Scope.NumRead(), *Folder.Path, *Scope.LeftOut(), Calls.Count == 0
            ? TEXT(" Nothing calls it here (an event the engine, a timer or a bound dispatcher fires is not a call).") : TEXT(""),
        InCode ? *FString::Printf(TEXT(" C++ declares it (%s): code, and a Blueprint that knows only that class, can call it unseen."), *InCode->GetName()) : TEXT("")), Result);
    return true;
}
} // namespace McpBPSlice
