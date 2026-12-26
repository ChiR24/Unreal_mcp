// Copyright (c) 2025 EngineWire Contributors
//
// What a script (McpScript.h) works out of numbers: (round n), (round n digits), (abs n), (floor n), (ceil n) and (sqrt n); of
// several, one by one or as one list, (min ...), (max ...) and (sum ...); (join list by), the text of a list's items; and (str a b ...),
// that of its values.

#include "Domains/Scripts/McpScript.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

namespace McpScript
{
FString WhatItIs(const TSharedPtr<FJsonValue>& Value)
{
    if (!Value.IsValid() || Value->IsNull())
    {
        return TEXT("null");
    }
    if (Value->Type != EJson::Object)
    {
        return McpHandlerUtils::JsonValueToString(Value).Left(60);
    }
    TArray<FString> Fields;
    for (const auto& Field : Value->AsObject()->Values) Fields.Emplace(*Field.Key);
    Fields.Sort();
    return TEXT("an object with ") + (Fields.Num() > 0 ? FString::Join(Fields, TEXT(", ")) : FString(TEXT("no field")));
}

FIntPoint FigureArgs(const McpGraphCode::FSExpr& Form)
{
    static const TPair<const TCHAR*, FIntPoint> Words[] = {
        {TEXT("round"), FIntPoint(1, 2)}, {TEXT("abs"), FIntPoint(1, 1)}, {TEXT("floor"), FIntPoint(1, 1)}, {TEXT("ceil"), FIntPoint(1, 1)}, {TEXT("sqrt"), FIntPoint(1, 1)},
        {TEXT("min"), FIntPoint(1, MAX_int32)}, {TEXT("max"), FIntPoint(1, MAX_int32)}, {TEXT("sum"), FIntPoint(1, MAX_int32)}, {TEXT("join"), FIntPoint(2, 2)}, {TEXT("str"), FIntPoint(1, MAX_int32)}};
    for (const TPair<const TCHAR*, FIntPoint>& Word : Words)
    {
        if (HeadIs(Form, Word.Key)) return Word.Value;
    }
    return FIntPoint::ZeroValue;
}

bool FRunner::Figure(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out)
{
    const FString& Word = Expr.Items[0].Text;
    const bool bList = Args[0]->Type == EJson::Array;
    if (Word == TEXT("join") || Word == TEXT("str"))
    {
        // (join " " list), as some languages order it, can mean nothing else.
        const bool bJoin = Word == TEXT("join");
        const TSharedPtr<FJsonValue> List = bJoin ? Args[bList ? 0 : 1] : MakeShared<FJsonValueArray>(Args);
        const TSharedPtr<FJsonValue> By = bJoin ? Args[bList ? 1 : 0] : MakeShared<FJsonValueString>(FString());
        if (List->Type != EJson::Array || By->Type != EJson::String)
        {
            return Fail(Expr.Line, TEXT("SCRIPT_TYPE"), TEXT("(join list by) takes a list and the text that goes between its items."));
        }
        if (SizeOf(List) + List->AsArray().Num() * SizeOf(By) > MaxValueNodes)
        {
            return Fail(Expr.Line, TEXT("SCRIPT_BUDGET"), ValueTooBig());
        }
        TArray<FString> Parts;
        for (const TSharedPtr<FJsonValue>& Item : List->AsArray())
        {
            Parts.Add(Apply(TEXT("+"), MakeShared<FJsonValueString>(FString()), Item)->AsString());
        }
        Out = MakeShared<FJsonValueString>(FString::Join(Parts, *By->AsString()));
        return true;
    }
    const bool bMany = FigureArgs(Expr).Y > 2;
    TArray<double> Numbers;
    bool bNumbers = true;
    for (const TSharedPtr<FJsonValue>& Each : bMany && bList && Args.Num() == 1 ? Args[0]->AsArray() : Args)
    {
        double& Number = Numbers.Add_GetRef(0.0);
        bNumbers &= Each.IsValid() && Each->Type == EJson::Number && Each->TryGetNumber(Number);
    }
    if (!bNumbers || (Numbers.Num() == 0 && Word != TEXT("sum")) || (Word == TEXT("sqrt") && Numbers[0] < 0.0))
    {
        return Fail(Expr.Line, TEXT("SCRIPT_TYPE"), FString::Printf(TEXT("(%s ...) takes %s."), *Word,
                    bMany ? TEXT("numbers, one by one or as one list with at least one in it") : Word == TEXT("round") ? TEXT("a number, and how many digits to keep behind the point (0 when left out)")
                    : Word == TEXT("sqrt") ? TEXT("a number from 0 up") : TEXT("a number")));
    }
    double Result = Numbers.Num() > 0 ? Numbers[0] : 0.0;
    if (Word == TEXT("round"))
    {
        const double Scale = FMath::Pow(10.0, Numbers.Num() > 1 ? FMath::Clamp(FMath::RoundToDouble(Numbers[1]), -9.0, 9.0) : 0.0);
        Result = FMath::RoundToDouble(Result * Scale) / Scale;
    }
    Result = Word == TEXT("abs") ? FMath::Abs(Result) : Word == TEXT("floor") ? FMath::FloorToDouble(Result) : Word == TEXT("ceil") ? FMath::CeilToDouble(Result)
        : Word == TEXT("sqrt") ? FMath::Sqrt(Result) : Result;
    for (int32 At = 1; bMany && At < Numbers.Num(); ++At)
    {
        Result = Word == TEXT("min") ? FMath::Min(Result, Numbers[At]) : Word == TEXT("max") ? FMath::Max(Result, Numbers[At]) : Result + Numbers[At];
    }
    Out = MakeShared<FJsonValueNumber>(Result);
    return true;
}
} // namespace McpScript
