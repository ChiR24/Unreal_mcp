// Copyright (c) 2025 EngineWire Contributors
//
// What a script (McpScript.h) makes of several values: an operator over all its operands, (range n), (range from to) and
// (nth list i); and of a run, for its reply: the calls it made and what its names held where it stopped.

#include "Domains/Scripts/McpScript.h"

namespace McpScript
{
namespace ScriptListParts
{
constexpr int32 MaxRange = 1000;
constexpr int32 MaxPlainValues = 40; // told of a run that stopped

// A number, true or false, or a list of up to four numbers (a place, a size).
bool IsPlain(const TSharedPtr<FJsonValue>& Value)
{
    const auto IsNumber = [](const TSharedPtr<FJsonValue>& Each) { return Each.IsValid() && Each->Type == EJson::Number; };
    if (!Value.IsValid() || Value->Type != EJson::Array)
    {
        return IsNumber(Value) || (Value.IsValid() && Value->Type == EJson::Boolean);
    }
    const TArray<TSharedPtr<FJsonValue>>& Items = Value->AsArray();
    return Items.Num() > 0 && Items.Num() <= 4 && !Items.ContainsByPredicate([&IsNumber](const TSharedPtr<FJsonValue>& Each) { return !IsNumber(Each); });
}
} // namespace ScriptListParts

TArray<FString> StepRows(const TArray<FStep>& Steps)
{
    TArray<TPair<const FStep*, int32>> Found;
    for (const FStep& Step : Steps)
    {
        TPair<const FStep*, int32>* Known = !Step.bSuccess ? nullptr : Found.FindByPredicate([&Step](const TPair<const FStep*, int32>& Row)
            { return Row.Key->bSuccess && Row.Key->Line == Step.Line && Row.Key->Capability == Step.Capability; });
        if (Known)
        {
            ++Known->Value;
            continue;
        }
        Found.Emplace(&Step, 1);
    }
    TArray<FString> Rows;
    for (const TPair<const FStep*, int32>& Row : Found)
    {
        const FStep& Step = *Row.Key;
        Rows.Add(FString::Printf(TEXT("line %d %s "), Step.Line, *Step.Capability) +
                 (!Step.bSuccess ? Step.ErrorCode + TEXT(": ") + Step.Message : Row.Value > 1 ? FString::Printf(TEXT("ok x%d"), Row.Value) : FString(TEXT("ok"))));
    }
    return Rows;
}

const TSharedPtr<FJsonValue>* Named(const FNames& Names, const FString& Name)
{
    if (const TSharedPtr<FJsonValue>* Exact = Names.Find(Name))
    {
        return Exact;
    }
    const TSharedPtr<FJsonValue>* Alike = nullptr;
    for (const auto& Each : Names)
    {
        if (Each.Key.Equals(Name, ESearchCase::IgnoreCase))
        {
            if (Alike)
            {
                return nullptr;
            }
            Alike = &Each.Value;
        }
    }
    return Alike;
}

TSharedPtr<FJsonObject> PlainValues(const FNames& Names)
{
    using namespace ScriptListParts;
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    int32 Left = MaxPlainValues;
    const auto Take = [&Left](const TSharedPtr<FJsonObject>& Into, const FString& Key, const TSharedPtr<FJsonValue>& Value)
    {
        if (Left > 0 && IsPlain(Value))
        {
            --Left;
            Into->SetField(Key, Value);
        }
    };
    for (const TPair<FString, TSharedPtr<FJsonValue>>& Name : Names)
    {
        if (!Name.Value.IsValid() || Name.Value->Type != EJson::Object)
        {
            Take(Out, Name.Key, Name.Value);
            continue;
        }
        const TSharedPtr<FJsonObject> Fields = MakeShared<FJsonObject>();
        for (const auto& Field : Name.Value->AsObject()->Values)
        {
            Take(Fields, FString(*Field.Key), Field.Value); // keyed by a shared string from 5.8
        }
        if (Fields->Values.Num() > 0)
        {
            Out->SetObjectField(Name.Key, Fields);
        }
    }
    return Out->Values.Num() > 0 ? Out : nullptr;
}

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
        if (PlainLinesOver())
        {
            return Fail(Expr.Line, TEXT("SCRIPT_DEADLINE"), Late() + TEXT("; nothing further ran."));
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
