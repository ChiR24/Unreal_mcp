// McpBPGraphBatchHold.cpp — a batch's variables and functions, added one after the other, compiled once (FMcpHoldCompiles).
// Nothing between two of them reads the compiled class: their names and types are read off the skeleton, which each
// addition makes anew. Of 5,762 Blueprint compiles in two days of real use 4,168 repeated one of the same call.

#include "Domains/BlueprintGraph/McpBPGraphBatchSteps.h"

#include "Domains/Blueprint/McpHoldCompiles.h"
#include "Domains/Blueprint/Variables/McpBPVariableObjectDefault.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpBlueprintGraphHandlers::GraphBatch
{
namespace BatchHoldParts
{
/** operations[Index] when it adds a variable or a function to the batch's own Blueprint; null for any other step and past the end. */
TSharedPtr<FJsonObject> Addition(const FBatchState& State, int32 Index)
{
    const TSharedPtr<FJsonObject>* Step = nullptr;
    if (!State.Steps || !State.Steps->IsValidIndex(Index) || !(*State.Steps)[Index].IsValid() || !(*State.Steps)[Index]->TryGetObject(Step) ||
        (*Step)->HasField(TEXT("blueprintPath")))
    {
        return nullptr;
    }
    const FString Edit = GetJsonStringField(*Step, TEXT("edit"));
    return Edit == TEXT("add_variable") || Edit == TEXT("add_function") ? *Step : TSharedPtr<FJsonObject>();
}
} // namespace BatchHoldParts

bool HoldsCompile(const FActionContext& Context, FBatchState& State, int32 Index)
{
    const TSharedPtr<FJsonObject> Step = McpMayHoldCompiles() ? BatchHoldParts::Addition(State, Index) : nullptr;
    if (!Step.IsValid() || !BatchHoldParts::Addition(State, Index + 1).IsValid())
    {
        return false;
    }
    // A variable that is there already is left as it is, its default too, so nothing of it is checked afterwards.
    if (FBlueprintEditorUtils::FindNewVariableIndex(Context.Blueprint, FName(*GetJsonStringField(Step, TEXT("variableName")))) == INDEX_NONE)
    {
        State.Held.Add(Index);
    }
    return true;
}

FString SettleHeld(const FActionContext& Context, FBatchState& State, FString& OutErrorCode)
{
    if (Context.Blueprint->IsPossiblyDirty())
    {
        McpSafeCompileBlueprint(Context.Blueprint); // the last of them was there already and compiled nothing
    }
    const TArray<int32> Held = MoveTemp(State.Held);
    State.Held.Reset();
    for (const int32 Index : Held)
    {
        const TSharedPtr<FJsonObject> Step = BatchHoldParts::Addition(State, Index);
        const TCHAR* Code = nullptr;
        const FString Fault = GetJsonStringField(Step, TEXT("edit")) != TEXT("add_variable") ? FString()
            : McpBlueprintHandlers::McpNewVariableFault(Context.Blueprint, GetJsonStringField(Step, TEXT("variableName")), Step->TryGetField(TEXT("defaultValue")), Code);
        if (!Fault.IsEmpty())
        {
            State.FailedIndex = Index;
            OutErrorCode = Code;
            return Fault;
        }
    }
    return FString();
}
} // namespace McpBlueprintGraphHandlers::GraphBatch
