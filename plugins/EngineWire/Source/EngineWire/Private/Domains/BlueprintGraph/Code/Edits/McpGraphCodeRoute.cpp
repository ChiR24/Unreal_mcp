// McpGraphCodeRoute.cpp — where each form of a write goes: an (event) into an event graph, an (fn) into its function. A function
// the Blueprint lacks is made first, as an event it lacks always was: it was refused, and a body of thousands of characters
// was sent a second time after add_function.

#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "BlueprintActionDatabase.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/Blueprint/McpHoldCompiles.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "EngineWireSubsystem.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "K2Node_FunctionEntry.h"

namespace McpGraphCode
{
namespace Write
{
namespace RouteParts
{
// The inputs an (fn) head lists, each Name or Name:Type, or (Name Type) as other Lisps write it, as add_function takes them.
// The types come out of the head, which then names the inputs alone, as the reader prints them.
TArray<TSharedPtr<FJsonValue>> TakeInputs(FSExpr& Head, FString& OutUntyped)
{
    TArray<TSharedPtr<FJsonValue>> Inputs;
    for (FSExpr& Each : Head.Items)
    {
        if (Each.Type == FSExpr::EType::List && Each.Items.Num() > 0)
        {
            FSExpr Word = Each.Items[0];
            Word.Text += Each.Items.Num() == 2 ? TEXT(":") + Each.Items[1].Text : FString();
            Each = MoveTemp(Word);
        }
        FString Name, Type;
        if (!Each.Text.Split(TEXT(":"), &Name, &Type) || Name.IsEmpty() || Type.IsEmpty())
        {
            OutUntyped = OutUntyped.IsEmpty() ? Each.Text : OutUntyped;
            continue;
        }
        Each.Text = Name;
        const TSharedPtr<FJsonObject> Input = MakeShared<FJsonObject>();
        Input->SetStringField(TEXT("name"), Name);
        Input->SetStringField(TEXT("type"), Type);
        Inputs.Add(MakeShared<FJsonValueObject>(Input));
    }
    return Inputs;
}

// The first input written with a type the function that is there does not give it: its body would be wired for that type
// without a word. Empty when there is none.
FString OtherType(const UEdGraph* Function, const TArray<TSharedPtr<FJsonValue>>& Inputs)
{
    TArray<UK2Node_FunctionEntry*> Entries;
    Function->GetNodesOfClass(Entries);
    for (const TSharedPtr<FJsonValue>& Input : Inputs)
    {
        const FString Name = Input->AsObject()->GetStringField(TEXT("name")), Type = Input->AsObject()->GetStringField(TEXT("type"));
        const TSharedPtr<FUserPinInfo>* Pin = Entries.Num() == 0 ? nullptr : Entries[0]->UserDefinedPins.FindByPredicate([&Name](const TSharedPtr<FUserPinInfo>& Each)
        {
            return Each->PinName.ToString().Equals(Name, ESearchCase::IgnoreCase);
        });
        if (Pin)
        {
            FEdGraphPinType Has = (*Pin)->PinType;
            Has.bIsReference = Has.bIsConst = false; // passed by reference, it is written as any other
            const McpBlueprintUtils::FTypeResolutionResult Written = McpBlueprintUtils::ResolvePinType(Type);
            if (!Written.bSuccess || !McpBlueprintUtils::SamePinTypeLoosely(Has, Written.PinType))
            {
                return FString::Printf(TEXT("%s is %s, not %s"), *Name, *McpBlueprintUtils::DescribePinType(Has), *Type);
            }
        }
    }
    return FString();
}

bool ReturnsValues(const TArray<FSExpr>& Items)
{
    return Items.ContainsByPredicate([](const FSExpr& Each)
    {
        return Each.Type == FSExpr::EType::List && ((Each.Items.Num() > 1 && Each.Items[0].Text == TEXT("return")) || ReturnsValues(Each.Items));
    });
}

// Why an (fn) form cannot make its function, which Blueprint lacks; Untyped is its first input with no type. Empty when it can.
FString CannotMake(const FSExpr& Form, const UBlueprint* Blueprint, const FString& Untyped)
{
    const FString Name = FormName(Form), Lacks = FString::Printf(TEXT("Line %d: %s has no function %s, "), Form.Line, *Blueprint->GetName(), *Name);
    return ReturnsValues(Form.Items) ? Lacks + TEXT("and code does not say what it returns: add it with its outputs (manage_blueprint add_function), then write its body.")
        : Untyped.IsEmpty() ? FString()
        : Lacks + FString::Printf(TEXT("and its input %s names no type. Give each input its type, (fn %s (%s:Float) ...), and it is made here."), *Untyped, *Name, *Untyped);
}
} // namespace RouteParts

FString RefusedAsWritten(const FString& Code, const FString& BlueprintPath, const FString& Earlier, FString& OutErrorCode)
{
    TArray<FSExpr> Forms;
    FString Why;
    OutErrorCode = TEXT("CODE_PARSE_ERROR");
    if (!ParseSExpr(Code, Forms, Why))
    {
        return Why;
    }
    UBlueprint* Blueprint = BlueprintPath.StartsWith(TEXT("/")) ? FindObject<UBlueprint>(nullptr, *McpToObjectPath(BlueprintPath)) : nullptr;
    Blueprint = McpCapabilityPrincipal::ActiveRequestPermitsObject(Blueprint) ? Blueprint : nullptr;
    for (FSExpr& Form : Forms)
    {
        OutErrorCode = TEXT("CODE_INVALID");
        Why = CheckForm(Form);
        if (Why.IsEmpty() && Blueprint && Form.Items[0].Text == TEXT("fn") && !Earlier.Contains(FormName(Form)) && !FindFunction(Blueprint, FormName(Form)))
        {
            FString Untyped;
            RouteParts::TakeInputs(Form.Items[2], Untyped);
            OutErrorCode = TEXT("FUNCTION_NOT_FOUND");
            Why = RouteParts::CannotMake(Form, Blueprint, Untyped);
        }
        if (!Why.IsEmpty())
        {
            return Why;
        }
    }
    return FString();
}

bool MakeFunctions(const McpBlueprintGraphHandlers::FActionContext& Context, TArray<FSExpr>& Forms, TOptional<McpBlueprintBehaviour::FSnapshot>& Before,
                   FString& OutError, FString& OutErrorCode)
{
    UBlueprint* Blueprint = Context.Blueprint;
    TArray<TPair<const FSExpr*, TArray<TSharedPtr<FJsonValue>>>> ToMake;
    for (FSExpr& Form : Forms)
    {
        if (!CheckForm(Form).IsEmpty() || Form.Items[0].Text != TEXT("fn"))
        {
            continue; // RouteForms says what is wrong with a form
        }
        FString Untyped;
        const TArray<TSharedPtr<FJsonValue>> Inputs = RouteParts::TakeInputs(Form.Items[2], Untyped);
        const FString Name = FormName(Form);
        if (const UEdGraph* There = FindFunction(Blueprint, Name))
        {
            const FString Other = RouteParts::OtherType(There, Inputs);
            if (!Other.IsEmpty())
            {
                OutErrorCode = TEXT("CODE_INVALID");
                OutError = FString::Printf(TEXT("Line %d: %s has a function %s already, with other inputs: %s. Name its inputs without a type, or name a new function."),
                                           Form.Line, *Blueprint->GetName(), *Name, *Other);
                return false;
            }
            continue;
        }
        if (ToMake.ContainsByPredicate([&Name](const auto& Each) { return FormName(*Each.Key).Equals(Name, ESearchCase::IgnoreCase); }))
        {
            continue;
        }
        OutError = RouteParts::CannotMake(Form, Blueprint, Untyped);
        if (!OutError.IsEmpty())
        {
            OutErrorCode = TEXT("FUNCTION_NOT_FOUND");
            return false;
        }
        ToMake.Emplace(&Form, Inputs);
    }
    if (ToMake.Num() == 0)
    {
        return true;
    }
    Before.Emplace(McpBlueprintBehaviour::TakeSnapshot(Blueprint));
    if (!Before->bRecoveryReady) {
        Before.Reset();
        OutError = TEXT("Could not preserve the prior Blueprint; no functions were added.");
        OutErrorCode = TEXT("BACKUP_FAILED");
        return false;
    }
    for (int32 Index = 0; Index < ToMake.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("subAction"), TEXT("add_function"));
        Payload->SetStringField(TEXT("blueprintPath"), Blueprint->GetOutermost()->GetName());
        Payload->SetStringField(TEXT("functionName"), FormName(*ToMake[Index].Key));
        Payload->SetArrayField(TEXT("inputs"), ToMake[Index].Value);
        const FString Id = FString::Printf(TEXT("%s#function%d"), *Context.RequestId, Index);
        // Compiled and saved with its body, by the write: each of the two ends the undo step, and an empty function is no
        // state to keep.
        const FMcpHoldCompiles Hold(true);
        const FMcpDeferAssetSaves DeferSave;
        const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&]
        {
            Context.Subsystem->RunHandlerInProcess(Id, TEXT("manage_blueprint"), Payload, Context.RequestingSocket);
        });
        if (!Reply.bSuccess)
        {
            OutErrorCode = Reply.ErrorCode;
            OutError = FString::Printf(TEXT("Line %d: %s"), ToMake[Index].Key->Line, *Reply.Message);
            return false;
        }
    }
    FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint); // calls to them are on the menu of this same write
    return true;
}

bool RouteForms(const McpBlueprintGraphHandlers::FActionContext& Context, const TArray<FSExpr>& Forms, TArray<FGraphPlan>& Plans, FString& OutError,
                FString& OutErrorCode)
{
    UBlueprint* Blueprint = Context.Blueprint;
    for (int32 At = 0; At < Forms.Num(); ++At)
    {
        const FSExpr& Form = Forms[At];
        OutError = CheckForm(Form);
        OutErrorCode = TEXT("CODE_INVALID");
        if (!OutError.IsEmpty())
        {
            return false;
        }
        const bool bFunction = Form.Items[0].Text == TEXT("fn");
        UEdGraph* Graph = bFunction ? FindFunction(Blueprint, FormName(Form)) : Context.TargetGraph;
        if (bFunction && !Graph)
        {
            OutError = FString::Printf(TEXT("Line %d: %s has no function %s."), Form.Line, *Blueprint->GetName(), *FormName(Form));
            OutErrorCode = TEXT("FUNCTION_NOT_FOUND");
            return false;
        }
        if (!bFunction && !(Graph && Blueprint->UbergraphPages.Contains(Graph)))
        {
            OutError = FString::Printf(TEXT("Line %d: (event %s) goes into an event graph, and %s has none by that name; graphName names "
                                            "the event graph (the first by default)."),
                                       Form.Line, *FormName(Form), *Blueprint->GetName());
            OutErrorCode = TEXT("GRAPH_NOT_FOUND");
            return false;
        }
        FGraphPlan* Plan = Plans.FindByPredicate([Graph](const FGraphPlan& Each) { return Each.Graph == Graph; });
        // The event graph's plan is built first: a custom event it makes is then on the menu of each function written after.
        Plan = Plan ? Plan : (bFunction ? &Plans.AddDefaulted_GetRef() : &Plans.InsertDefaulted_GetRef(0));
        Plan->Graph = Graph;
        Plan->Forms.Add(At);
    }
    return true;
}
} // namespace Write
} // namespace McpGraphCode
