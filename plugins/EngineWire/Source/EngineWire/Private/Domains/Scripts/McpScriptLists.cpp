// Copyright (c) 2025 EngineWire Contributors
//
// What a script (McpScript.h) reads of a value, and makes of several: a path into one, an operator over all its operands,
// (range n), (range from to), (nth list i), (len list) and (split text by); and of a run, for its reply: the calls it made and what its names held where it stopped.

#include "Domains/Scripts/McpScript.h"
#include "Domains/Scripts/Values/McpScriptForms.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

namespace McpScript
{
namespace ScriptListParts
{
constexpr int32 MaxRange = 10000;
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

// The place of .x or .yaw in a list of up to four numbers: one reply gives a place or a turn as a list, another by name.
int32 PartOfPlace(const TSharedPtr<FJsonValue>& Value, const FString& Part)
{
    const TCHAR* const Names[][2] = {{TEXT("x"), TEXT("pitch")}, {TEXT("y"), TEXT("yaw")}, {TEXT("z"), TEXT("roll")}, {TEXT("w"), TEXT("w")}};
    for (int32 At = 0; At < UE_ARRAY_COUNT(Names) && IsPlain(Value); ++At)
    {
        if (Part == Names[At][0] || Part == Names[At][1])
        {
            return At;
        }
    }
    return INDEX_NONE;
}
} // namespace ScriptListParts

TArray<FString> StepRows(const TArray<FStep>& Steps)
{
    TArray<TPair<const FStep*, int32>> Found;
    for (const FStep& Step : Steps)
    {
        TPair<const FStep*, int32>* Known = Found.FindByPredicate([&Step](const TPair<const FStep*, int32>& Row)
            { return Row.Key->bSuccess == Step.bSuccess && Row.Key->Line == Step.Line && Row.Key->Capability == Step.Capability && (Step.bSuccess || Row.Key->Message == Step.Message); });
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
        Rows.Add(FString::Printf(TEXT("line %s %s "), *LineOf(Step.Line), *Step.Capability) +
                 (Step.bSuccess ? FString(TEXT("ok")) : Step.ErrorCode + TEXT(": ") + Step.Message) + (Row.Value > 1 ? FString::Printf(TEXT(" x%d"), Row.Value) : FString()));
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

TSharedPtr<FJsonValue> ReadPath(const FString& Path, const FNames& Names, FString& OutError)
{
    TArray<FString> Parts;
    Path.ParseIntoArray(Parts, TEXT("."));
    const TSharedPtr<FJsonValue>* Root = Parts.Num() > 0 ? Named(Names, Parts[0]) : nullptr;
    if (!Root)
    {
        OutError = FString::Printf(TEXT("%s is not bound."), *Path);
        return nullptr;
    }
    TSharedPtr<FJsonValue> At = *Root;
    TSharedPtr<FJsonObject> Outer; // the object At was read from
    for (int32 Step = 1; Step < Parts.Num(); ++Step)
    {
        const FString& Part = Parts[Step];
        TSharedPtr<FJsonValue> Next;
        if (At.IsValid() && At->Type == EJson::Array)
        {
            const TArray<TSharedPtr<FJsonValue>>& Items = At->AsArray();
            const int32 Index = Part.IsNumeric() ? FCString::Atoi(*Part) : ScriptListParts::PartOfPlace(At, Part);
            Next = Items.IsValidIndex(Index) ? Items[Index] : nullptr;
        }
        else if (At.IsValid() && At->Type == EJson::Object)
        {
            // Wherever its contract puts a field: one a capability does not declare is folded under details, and one it
            // comes to declare moves out of there. A path that names either place finds the other.
            const TSharedPtr<FJsonObject> Own = At->AsObject();
            const TSharedPtr<FJsonObject>* Folded = nullptr;
            Next = Own->TryGetField(Part);
            if (!Next.IsValid() && Own->TryGetObjectField(TEXT("details"), Folded)) Next = (*Folded)->TryGetField(Part);
            if (!Next.IsValid() && Outer.IsValid() && Parts[Step - 1] == TEXT("details")) Next = Outer->TryGetField(Part);
            if (!Next.IsValid() && Part == TEXT("details") && Step + 1 < Parts.Num()) Next = At;
            // A field whose own name has dots: list's propertyNames answer under PointLightComponent.Intensity.
            FString Whole = Part;
            for (int32 To = Step + 1; !Next.IsValid() && To < Parts.Num(); ++To)
            {
                Whole += TEXT(".") + Parts[To];
                Next = Own->TryGetField(Whole);
                Step = Next.IsValid() ? To : Step;
            }
            Next = Next.IsValid() ? Next : FieldAlike(*Own, Part);
            Outer = Own;
        }
        if (!Next.IsValid())
        {
            TArray<FString> Fields;
            if (At.IsValid() && At->Type == EJson::Object)
            {
                // What details folds is read by its own name too, so it is named here.
                const TSharedPtr<FJsonObject>* Folded = nullptr;
                for (const auto& Field : At->AsObject()->Values) Fields.Emplace(*Field.Key);
                if (At->AsObject()->TryGetObjectField(TEXT("details"), Folded))
                    for (const auto& Field : (*Folded)->Values) Fields.AddUnique(FString(*Field.Key));
                Fields.Sort();
            }
            OutError = FString::Printf(TEXT("%s has no %s%s"), *FString::Join(TArray<FString>(Parts.GetData(), Step), TEXT(".")), *Part,
                                       Fields.Num() > 0 ? *FString::Printf(TEXT("; it has: %s."), *FString::Join(Fields, TEXT(", ")))
                                       : At.IsValid() && At->Type == EJson::Array
                                           ? At->AsArray().Num() == 0 ? TEXT(": the list is empty, what it was read from found nothing. (if list ...) asks that first.")
                                                                      : *FString::Printf(TEXT(" (a list of %d)."), At->AsArray().Num())
                                           : At.IsValid() && !At->IsNull() ? *FString::Printf(TEXT(": it is %s."), *McpHandlerUtils::JsonValueToString(At).Left(60))
                                                                           : TEXT(": it is null."));
            return nullptr;
        }
        At = Next;
    }
    return At;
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
    Out = Args.Num() == 1 && Head == TEXT("-") ? Apply(Head, MakeShared<FJsonValueNumber>(0.0), Args[0]) : Args[0]; // (- a) is its negative, (+ a) a itself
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
    double From = 0.0, To = 0.0, Step = 1.0;
    const bool bNumbers = Args.Num() == 1 ? Args[0]->TryGetNumber(To) : Args[0]->TryGetNumber(From) && Args[1]->TryGetNumber(To) && (Args.Num() == 2 || Args[2]->TryGetNumber(Step));
    if (!bNumbers || Step == 0.0 || (To - From) / Step > MaxRange)
    {
        return Fail(Expr.Line, TEXT("SCRIPT_TYPE"), FString::Printf(TEXT("(range n), (range from to) or (range from to step) takes numbers and gives at most %d."), MaxRange));
    }
    // Counted, not stepped: past 2^53 adding 1 left a double where it was, and the loop never ended. A hair less, or 1 to 1.3 by 0.1 is four.
    const double Start = Args.Num() == 3 ? From : FMath::CeilToDouble(From);
    const int32 Count = static_cast<int32>(FMath::Clamp(FMath::CeilToDouble((To - Start) / Step - 1.e-9), 0.0, static_cast<double>(MaxRange)));
    TArray<TSharedPtr<FJsonValue>> Items;
    for (int32 Index = 0; Index < Count; ++Index)
    {
        Items.Add(MakeShared<FJsonValueNumber>(Start + Index * Step));
    }
    Out = MakeShared<FJsonValueArray>(Items);
    return true;
}

// The item at i, counted from 0: a path into a name (spots.0) takes only a written number. A written -1 is the last one, as elsewhere;
// one worked out is a slip, and is told.
bool FRunner::Nth(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out)
{
    double At = 0.0;
    const bool bList = Args[0]->Type == EJson::Array && Args[1]->Type == EJson::Number && Args[1]->TryGetNumber(At);
    if (bList && At < 0.0 && Expr.Items[2].Type == McpGraphCode::FSExpr::EType::Int && -At <= Args[0]->AsArray().Num()) At += Args[0]->AsArray().Num();
    if (!bList || At != FMath::FloorToDouble(At) || At < 0.0 || At >= Args[0]->AsArray().Num())
    {
        Out = Args.Num() > 2 ? Args[2] : nullptr; // (nth list i instead)
        return Out.IsValid() || Fail(Expr.Line, TEXT("SCRIPT_VALUE"), bList ? FString::Printf(TEXT("(nth list i): i is %g, and the list holds %d items, the first at 0."), At, Args[0]->AsArray().Num())
                                                           : FString(TEXT("(nth list i) takes a list and a whole number.")));
    }
    Out = Args[0]->AsArray()[static_cast<int32>(At)];
    return true;
}

bool FRunner::Len(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out)
{
    if (Args[0]->Type != EJson::Array && Args[0]->Type != EJson::String && Args[0]->Type != EJson::Object)
    {
        return Fail(Expr.Line, TEXT("SCRIPT_TYPE"), TEXT("(len list) counts the items of a list, the fields of an object, or the characters of a text; this is ") + WhatItIs(Args[0]) + TEXT("."));
    }
    Out = MakeShared<FJsonValueNumber>(Args[0]->Type == EJson::Array ? Args[0]->AsArray().Num() : Args[0]->Type == EJson::Object ? Args[0]->AsObject()->Values.Num() : Args[0]->AsString().Len());
    return true;
}

// Whether a text holds another, in any case as every filter takes it, or a list a value; null, as a row without the field reads,
// holds nothing.
bool FRunner::Contains(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out)
{
    const bool bList = Args[0]->Type == EJson::Array;
    if (!bList && !Args[0]->IsNull() && (Args[0]->Type != EJson::String || Args[1]->Type != EJson::String))
    {
        return Fail(Expr.Line, TEXT("SCRIPT_TYPE"), TEXT("(contains text part) takes two texts, or a list and the value to look for in it."));
    }
    Out = MakeShared<FJsonValueBoolean>(bList ? Args[0]->AsArray().ContainsByPredicate([&Args](const TSharedPtr<FJsonValue>& Each) { return IsTrue(Apply(TEXT("=="), Each, Args[1])); })
                                              : Args[0]->Type == EJson::String && Args[0]->AsString().Contains(Args[1]->AsString()));
    return true;
}
} // namespace McpScript
