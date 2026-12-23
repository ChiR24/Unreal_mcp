// Copyright (c) 2025 EngineWire Contributors
//
// The list forms of a script (McpScript.h): (range n), (range from to) and (nth list i).

#include "Domains/Scripts/McpScript.h"

namespace McpScript
{
namespace ScriptListParts
{
constexpr int32 MaxRange = 1000;
} // namespace ScriptListParts

bool FRunner::Range(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out)
{
    using ScriptListParts::MaxRange;
    double From = 0.0;
    double To = 0.0;
    const bool bNumbers = Args.Num() == 1 ? Args[0]->TryGetNumber(To) : Args[0]->TryGetNumber(From) && Args[1]->TryGetNumber(To);
    if (!bNumbers || To - From > MaxRange)
    {
        return Fail(Expr.Line, TEXT("SCRIPT_TYPE"), FString::Printf(TEXT("(range n) or (range from to) takes whole numbers, at most %d apart."), MaxRange));
    }
    // Counted, not stepped: past 2^53 adding 1 left a double where it was, and the loop never ended.
    const double Start = FMath::CeilToDouble(From);
    const int32 Count = To > Start ? FMath::Min(MaxRange, static_cast<int32>(FMath::CeilToDouble(To - Start))) : 0;
    TArray<TSharedPtr<FJsonValue>> Items;
    for (int32 Index = 0; Index < Count; ++Index)
    {
        Items.Add(MakeShared<FJsonValueNumber>(Start + Index));
    }
    Out = MakeShared<FJsonValueArray>(Items);
    return true;
}

// The item at i, counted from 0: a path into a name (spots.0) takes only a written number.
bool FRunner::Nth(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out)
{
    double At = 0.0;
    const bool bList = Args.Num() == 2 && Args[0]->Type == EJson::Array && Args[1]->Type == EJson::Number && Args[1]->TryGetNumber(At);
    if (!bList || At != FMath::FloorToDouble(At) || At < 0.0 || At >= Args[0]->AsArray().Num())
    {
        return Fail(Expr.Line, TEXT("SCRIPT_VALUE"), bList ? FString::Printf(TEXT("(nth list i): i is %g, and the list holds %d items, the first at 0."), At, Args[0]->AsArray().Num())
                                                           : FString(TEXT("(nth list i) takes a list and a whole number.")));
    }
    Out = Args[0]->AsArray()[static_cast<int32>(At)];
    return true;
}
} // namespace McpScript
