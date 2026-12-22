// A static slice over one member variable (Weiser's program slicing, the question the Whyline answers): who sets it,
// on what paths and behind which Branches, and who reads it. Exec paths and dominators come from the lint's flow
// (McpBPLintFlow.h).

#include "Domains/BlueprintGraph/Slice/McpBPSlice.h"

#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "Domains/BlueprintGraph/Slice/McpBPSliceWriters.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"

namespace McpBPSlice
{
bool Touches(const UEdGraphNode* Node, const UBlueprint* Owner, FName Variable, bool& bOutSet)
{
    const UK2Node_Variable* Var = Cast<UK2Node_Variable>(Node);
    bOutSet = Cast<UK2Node_VariableSet>(Node) != nullptr;
    return Var && (bOutSet || Cast<UK2Node_VariableGet>(Node)) && Var->GetVarName() == Variable
        && CanMean(Var->GetVariableSourceClass(), Owner);
}

bool HandleSlice(const McpBlueprintGraphHandlers::FActionContext& Context)
{
    if (Context.SubAction == TEXT("slice_function"))
    {
        return HandleSliceFunction(Context);
    }
    if (Context.SubAction != TEXT("slice_variable"))
    {
        return false;
    }
    UBlueprint* Owner = Context.Blueprint;
    const FName Variable(*GetJsonStringField(Context.Payload, TEXT("variable")));
    const UClass* Class = Owner->SkeletonGeneratedClass;
    if (!Class)
    {
        Class = Owner->GeneratedClass;
    }
    if (Variable.IsNone() || !Class || !FindFProperty<FProperty>(Class, Variable))
    {
        FString Names;
        for (const FBPVariableDescription& Each : Owner->NewVariables)
        {
            Names += (Names.IsEmpty() ? TEXT("") : TEXT(", ")) + Each.VarName.ToString();
        }
        Context.SendError(FString::Printf(TEXT("%s has no variable '%s'. Its own variables: %s."), *Owner->GetName(),
                                          *Variable.ToString(), Names.IsEmpty() ? TEXT("none") : *Names), TEXT("VARIABLE_NOT_FOUND"));
        return true;
    }
    const FNormalizedAssetPath Folder = NormalizeAssetPath(GetJsonStringField(Context.Payload, TEXT("scope"), TEXT("/Game")));
    if (!Folder.bIsValid)
    {
        Context.SendError(Folder.ErrorMessage, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    FScope Scope(Folder.Path, FMath::Clamp(GetJsonIntField(Context.Payload, TEXT("maxBlueprints"), 200), 1, 1000));
    TSharedPtr<FJsonObject> Result = Slice(Owner, Variable, Scope);
    Scope.Describe(Folder.Path, *Result);
    Context.NameBlueprint(Result, false);
    const bool bDead = Result->HasField(TEXT("deadWrite"));
    const UClass* InCode = DeclaredInCode(Owner, Variable);
    Context.SendResponse(FString::Printf(TEXT("%s.%s: %d writer(s), %d reader(s) in %d Blueprint(s) under %s.%s%s%s"),
        *Owner->GetName(), *Variable.ToString(), int32(Result->GetNumberField(TEXT("writerCount"))), int32(Result->GetNumberField(TEXT("readerCount"))),
        Scope.NumRead(), *Folder.Path, *Scope.LeftOut(),
        bDead ? TEXT(" Set but never read in a graph (a widget binding or Anim Blueprint property access is not read here).") : TEXT(""),
        InCode ? *FString::Printf(TEXT(" C++ declares it (%s): code, and a Blueprint that knows only that class, can use it unseen."), *InCode->GetName()) : TEXT("")), Result);
    return true;
}

TSharedPtr<FJsonObject> Slice(UBlueprint* Owner, FName Variable, FScope& Scope)
{
    using namespace McpBPSliceDetail;
    // Found first and described after: describing a writer can load the Blueprints that call its function.
    TArray<FFoundNode> Sets, Gets;
    int32 WriterCount = 0, ReaderCount = 0;
    for (const UBlueprint* Blueprint : Scope.Of(Owner, Variable))
    {
        TArray<UEdGraph*> Graphs;
        Blueprint->GetAllGraphs(Graphs);
        for (const UEdGraph* Graph : Graphs)
        {
            if (!Graph)
            {
                continue;
            }
            for (const UEdGraphNode* Node : Graph->Nodes)
            {
                bool bSet = false;
                if (!Node || !Touches(Node, Owner, Variable, bSet))
                {
                    continue;
                }
                int32& Count = bSet ? WriterCount : ReaderCount;
                if (++Count <= MaxRows)
                {
                    (bSet ? Sets : Gets).Emplace(Blueprint, Node);
                }
            }
        }
    }
    const TArray<TSharedPtr<FJsonValue>> Writers = WriterRows(Sets, Scope);
    TArray<TSharedPtr<FJsonValue>> Readers;
    for (const FFoundNode& Get : Gets)
    {
        Readers.Add(MakeShared<FJsonValueObject>(NodeRow(Get.Key, Get.Value)));
    }

    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetStringField(TEXT("variable"), Variable.ToString());
    Result->SetArrayField(TEXT("writers"), Writers);
    Result->SetArrayField(TEXT("readers"), Readers);
    Result->SetNumberField(TEXT("writerCount"), WriterCount);
    Result->SetNumberField(TEXT("readerCount"), ReaderCount);
    if (WriterCount > 0 && ReaderCount == 0)
    {
        Result->SetBoolField(TEXT("deadWrite"), true);
    }
    return Result;
}
} // namespace McpBPSlice
