// Copyright (c) 2025 EngineWire Contributors
//
// What a script (McpScript.h) makes of several values: an operator over all its operands, (range n), (range from to) and
// (nth list i).

#include "Domains/Scripts/McpScript.h"

#include "HAL/PlatformTime.h"

namespace McpScript
{
namespace ScriptListParts
{
constexpr int32 MaxRange = 1000;
} // namespace ScriptListParts

FString ValueTooBig()
{
    return FString::Printf(TEXT("the value would hold over %d items, 16 characters of text counting as one and a value used twice counting twice."), MaxValueNodes);
}

// Left to right, (- a b c) as (- (- a b) c). Each step copies what is joined so far, so a long (+ a a a ...) asks the deadline
// too. What + joins is counted as (list ...) is, and before it is made: a few lines doubling a list built one no walk of it
// finishes, and thirty doubling a text one that no string holds, which ended the editor.
bool FRunner::Fold(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out)
{
    const FString& Head = Expr.Items[0].Text;
    Out = Args[0];
    int64 Nodes = SizeOf(Args[0]);
    for (int32 At = 1; At < Args.Num() && Out.IsValid(); ++At)
    {
        if (FPlatformTime::Seconds() > Limits.DeadlineSeconds)
        {
            return Fail(Expr.Line, TEXT("SCRIPT_DEADLINE"), TEXT("the script ran past its deadline (deadlineMs); nothing further ran."));
        }
        Nodes += SizeOf(Args[At]);
        if (HeadIs(Expr, TEXT("+")) && Nodes > MaxValueNodes)
        {
            return Fail(Expr.Line, TEXT("SCRIPT_BUDGET"), ValueTooBig());
        }
        Out = Apply(Head, Out, Args[At]);
    }
    if (Out.IsValid() && Out->Type == EJson::Array)
    {
        Sizes.Add(Out, Nodes);
    }
    return Out.IsValid() || Fail(Expr.Line, TEXT("SCRIPT_TYPE"), FString::Printf(TEXT("(%s a b) takes two numbers here (+ also joins text, or two lists; / never divides by 0)."), *Head));
}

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
