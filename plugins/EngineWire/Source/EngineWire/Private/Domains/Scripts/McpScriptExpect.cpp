// Copyright (c) 2025 EngineWire Contributors
//
// What a script (McpScript.h) does where something does not hold: (expect ...), a condition the script holds or an assertion
// in execute's expect language, stops it; (try value instead) goes on with another value. What a field reads as that its
// holder can have and has not. And (map ...) and (filter ...), whose finished turns are kept when a later one stops the run. And (nth list i).

#include "Domains/Scripts/McpScript.h"
#include "Domains/Scripts/Values/McpScriptForms.h"

#include "Domains/Debug/Contracts/McpContracts.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Internationalization/Regex.h"
#include "Misc/ScopeExit.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"

namespace McpScript
{
bool FRunner::Expect(const McpGraphCode::FSExpr& Form, FNames& Names)
{
    TSharedPtr<FJsonValue> Value;
    // Judged now, in execute's expect language; anything but ok stops the script, which then rolls back.
    TSharedPtr<McpPratt::FNode> Root;
    FString Why;
    if (!Eval(Form.Items[1], Names, Value))
    {
        return false;
    }
    if (Value.IsValid() && Value->Type == EJson::Boolean) // a value the script holds, e.g. (expect (== r.verdict "pass"))
    {
        return Value->AsBool() || Fail(Form.Line, TEXT("EXPECTATION_FAILED"), TEXT("the condition it expects is false."));
    }
    const FString Assertion = Value.IsValid() && Value->Type == EJson::String ? Value->AsString() : FString();
    if (Assertion.IsEmpty() || !McpPratt::Parse(Assertion, Root, Why))
    {
        return Fail(Form.Line, TEXT("SCRIPT_INVALID"), Assertion.IsEmpty() ? FString(TEXT("(expect ...) takes assertion text or a condition.")) : FString::Printf(TEXT("'%s': %s"), *Assertion, *Why));
    }
    TSharedPtr<FJsonValue> Held; // judged when first met: in a pass after a wait, later steps may have changed what it read
    if (Recall(Held))
    {
        return true;
    }
    if (McpContracts::JudgesLook(Root) && !McpLook::LookFrameReady())
    {
        return AwaitFrame(Form.Line); // its look is drawn in the next frame, which captures the sky it is lit by
    }
    const McpContracts::FVerdict Verdict = McpContracts::Judge(Root, McpHandlerUtils::GetPlayOrEditorWorld(), nullptr);
    return Verdict.Verdict == TEXT("ok") ? Remember(nullptr) :
           Fail(Form.Line, TEXT("EXPECTATION_FAILED"), FString::Printf(TEXT("expected '%s': %s (%s)."), *Assertion, *Verdict.Verdict, *Verdict.Actual));
}

// A measurement of minutes was lost to its last step: the player gone for a moment, between a death and the level that comes
// again. value, or instead (null when left out) where a step in it answers with an error, or it reads a field that is not
// there: half of the first 34 of these tried a path alone, (try hit.actorName 0), and stopped at it.
bool FRunner::Try(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out)
{
    const int32 Last = Expr.Items.Num() - 1;
    for (int32 At = 1; At < FMath::Max(2, Last); ++At) // (try a b instead) tries each but the last
    {
        bool bGot = false;
        {
            const TGuardValue<bool> Tries(bTrying, true);
            const TGuardValue<bool> Strict(bReturning, false); // a (return ...) reads such a field as null, and there would be nothing to catch
            bGot = Eval(Expr.Items[At], Names, Out);
        }
        if (!bGot && !Caught())
        {
            return false;
        }
        // A path alone may lead to a field its reply can hold and this one left out.
        const bool bPath = Expr.Items[At].Type == McpGraphCode::FSExpr::EType::Symbol || IsPathOff(Expr.Items[At]);
        if (bGot && (Last == 1 || !bPath || !Out.IsValid() || !Out->IsNull()))
        {
            return true;
        }
    }
    Out = MakeShared<FJsonValueNull>();
    return Last == 1 || Eval(Expr.Items[Last], Names, Out);
}

// (map item list stmt ... value) collects a list: a loop's lets bind nothing outside it, so none could gather one. What an item
// takes before its value (set a sound, measure it) goes before it. (filter item list stmt ... cond) keeps the items cond holds for.
bool FRunner::Each(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out)
{
    const FOver To = Over(Expr);
    TSharedPtr<FJsonValue> List;
    if (!Eval(*To.List, Names, List))
    {
        return false;
    }
    if (!List.IsValid() || List->Type != EJson::Array)
    {
        return Fail(Expr.Line, TEXT("SCRIPT_TYPE"), FString::Printf(TEXT("(%s %s ...) goes over a list, and this is %s."), *Expr.Items[0].Text, *To.Item->Text, *WhatItIs(List)));
    }
    const bool bFilter = HeadIs(Expr, TEXT("filter"));
    TArray<TSharedPtr<FJsonValue>> Made;
    // A run that stops in a later turn still tells what the finished ones gave: minutes of measuring were lost with it.
    ON_SCOPE_EXIT { if (!ErrorCode.IsEmpty() && Made.Num() > 0) { Gathered = Made; } };
    int64 Nodes = 1;
    for (const TSharedPtr<FJsonValue>& Item : List->AsArray())
    {
        FNames Inner = Names;
        Inner.Add(To.Item->Text, Item);
        TSharedPtr<FJsonValue> Value;
        if (!Stmts(*To.Body, To.From, To.Body->Num(), MoveTemp(Inner), &Value))
        {
            return false;
        }
        if (bReturned)
        {
            break;
        }
        if (bFilter && !IsTrue(Value))
        {
            continue;
        }
        if ((Nodes += SizeOf(Made.Add_GetRef(bFilter ? Item : Value))) > MaxValueNodes)
        {
            return Fail(Expr.Line, TEXT("SCRIPT_BUDGET"), ValueTooBig());
        }
    }
    Out = MakeShared<FJsonValueArray>(Made);
    return true;
}

bool FRunner::Let(const McpGraphCode::FSExpr& Form, FNames& Names, TSharedPtr<FJsonValue>* Value)
{
    const bool bScoped = IsScoped(Form);
    TSharedPtr<FJsonValue> Own;
    if (!(bScoped ? Eval(Form.Items[2], Names, Own) : Block(Form.Items, 2, Form.Items.Num(), Names, Own)))
    {
        return false;
    }
    Names.Add(Form.Items[1].Text, Own);
    if (Value) *Value = Own;
    return !bScoped || Stmts(Form.Items, 3, Form.Items.Num(), Names, Value);
}

namespace
{
// What a value of Shape can hold: the fields declared of it, or of its rows, and those its description names. Most lists spell their
// rows out there alone, and a capital inside a word (pinName, staticMesh) tells a field from prose.
TSharedRef<FJsonObject> CanHold(const TSharedPtr<FJsonObject>& Shape)
{
    using McpHandlerUtils::GetObjectFieldOrNull;
    const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>(), Fields = MakeShared<FJsonObject>();
    const TSharedPtr<FJsonObject> Items = GetObjectFieldOrNull(Shape, TEXT("items"));
    if (const TSharedPtr<FJsonObject> Written = GetObjectFieldOrNull(Items.IsValid() ? Items : Shape, TEXT("properties")))
    {
        Fields->Values = Written->Values;
    }
    static const FRegexPattern FieldName(TEXT("\\b[a-z]+[A-Z][A-Za-z]*\\b"));
    FRegexMatcher Named(FieldName, Shape.IsValid() ? GetJsonStringField(Shape, TEXT("description")) : FString());
    while (Named.FindNext())
    {
        if (!Fields->HasField(Named.GetCaptureGroup(0))) Fields->SetObjectField(Named.GetCaptureGroup(0), MakeShared<FJsonObject>());
    }
    Out->SetObjectField(TEXT("properties"), Fields);
    return Out;
}
} // namespace

// What a call answered, and every object in it, by what it can hold (CanHold) and, of a list's rows, what any row of the list has.
// Three scripts of a day stopped at a component without a mesh or a ray that met nothing, whose neighbours in the list had the
// field that was read, and five of four days at a pin without a default. A list inside a row that is described at the top of the
// reply alone (the pins of nodes) holds what it does there.
void FRunner::Declare(const TSharedPtr<FJsonObject>& Object, const TSharedPtr<FJsonObject>& Schema, const TSharedPtr<FJsonObject>& Reply)
{
    using McpHandlerUtils::GetObjectFieldOrNull;
    Declared.Add(Object.Get(), Schema);
    const TSharedPtr<FJsonObject> Fields = GetObjectFieldOrNull(Schema, TEXT("properties")), Top = GetObjectFieldOrNull(Reply, TEXT("properties"));
    for (const auto& Field : Object->Values)
    {
        TArray<TSharedPtr<FJsonObject>> Rows; // the objects it is or lists
        const bool bList = Field.Value.IsValid() && Field.Value->Type == EJson::Array;
        for (const TSharedPtr<FJsonValue>& Each : bList ? Field.Value->AsArray() : TArray<TSharedPtr<FJsonValue>>{Field.Value})
        {
            const TSharedPtr<FJsonObject>* Inner = nullptr;
            if (Each.IsValid() && Each->Type == EJson::Object && Each->TryGetObject(Inner))
            {
                Rows.Add(*Inner);
            }
        }
        if (Rows.Num() == 0)
        {
            continue;
        }
        const FString Name(*Field.Key);
        const TSharedPtr<FJsonObject> Own = GetObjectFieldOrNull(Fields, Name);
        const TSharedRef<FJsonObject> Row = CanHold(Own.IsValid() && Own->Values.Num() > 0 ? Own : GetObjectFieldOrNull(Top, Name));
        const TSharedPtr<FJsonObject> Holds = Row->GetObjectField(TEXT("properties"));
        for (const TSharedPtr<FJsonObject>& Each : Rows)
        {
            for (const auto& Held : Each->Values)
            {
                if (!Holds->HasField(FString(*Held.Key))) Holds->SetObjectField(FString(*Held.Key), MakeShared<FJsonObject>());
            }
        }
        for (const TSharedPtr<FJsonObject>& Each : Rows)
        {
            Declare(Each, Row, Reply);
        }
    }
}

// The value of a field its holder can have and has not: null, an empty list where a list goes, and success, which is left out
// where it is true. None for any other path.
TSharedPtr<FJsonValue> FRunner::Unsent(const FString& Path, const FNames& Names) const
{
    FString Holder, Field, Ignored, Type;
    const TSharedPtr<FJsonValue> At = Path.Split(TEXT("."), &Holder, &Field, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ? ReadPath(Holder, Names, Ignored) : nullptr;
    const TSharedPtr<FJsonObject>* Held = nullptr;
    const TSharedPtr<FJsonObject> Schema = At.IsValid() && At->Type == EJson::Object && At->TryGetObject(Held) ? Declared.FindRef(Held->Get()) : nullptr;
    const TSharedPtr<FJsonObject> Shape = McpHandlerUtils::GetObjectFieldOrNull(McpHandlerUtils::GetObjectFieldOrNull(Schema, TEXT("properties")), Field);
    if (!Shape.IsValid())
    {
        return nullptr;
    }
    if (Field == TEXT("success"))
    {
        return MakeShared<FJsonValueBoolean>(true);
    }
    if (Shape->TryGetStringField(TEXT("type"), Type) && Type == TEXT("array"))
    {
        return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>());
    }
    return MakeShared<FJsonValueNull>();
}

// Only a step's own answer, or a value that is not there, or is nothing one can count or go over, (len row.code) of a row without
// one: a refused parameter is a mistake in the script, and an engine error under a step that answered success, a change outside
// the caller's paths, the step budget and the deadline end the run wherever they are met.
bool FRunner::Caught()
{
    if (ErrorCode != TEXT("SCRIPT_VALUE") && ErrorCode != TEXT("SCRIPT_TYPE") && (!bStepFailed || !Contained()))
    {
        return false;
    }
    bStepFailed = false;
    Error.Reset();
    ErrorCode.Reset();
    StepDetail.Reset();
    Bound.Reset();
    Gathered.Reset();
    return true;
}

// The item at i, counted from 0: a path into a name (spots.0) takes only a written number. A written -1 is the last one, as elsewhere;
// one worked out is a slip, and is told.
bool FRunner::Nth(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out)
{
    // Of a row the field of that name: one with a blank ("Scale Alpha"), or worked out as the script runs.
    if (Args[0]->Type == EJson::Object && Args[1]->Type == EJson::String)
    {
        FString Why;
        FNames Row;
        Row.Add(TEXT("row"), Args[0]);
        Out = ReadPath(TEXT("row.") + Args[1]->AsString(), Row, Why);
        Out = Out.IsValid() || Args.Num() < 3 ? Out : Args[2];
        return Out.IsValid() || Fail(Expr.Line, TEXT("SCRIPT_VALUE"), Why);
    }
    double At = 0.0;
    const bool bList = Args[0]->Type == EJson::Array && Args[1]->Type == EJson::Number && Args[1]->TryGetNumber(At);
    if (bList && At < 0.0 && Expr.Items[2].Type == McpGraphCode::FSExpr::EType::Int && -At <= Args[0]->AsArray().Num()) At += Args[0]->AsArray().Num();
    if (!bList || At != FMath::FloorToDouble(At) || At < 0.0 || At >= Args[0]->AsArray().Num())
    {
        Out = Args.Num() > 2 ? Args[2] : nullptr; // (nth list i instead)
        return Out.IsValid() || Fail(Expr.Line, TEXT("SCRIPT_VALUE"), bList ? FString::Printf(TEXT("(nth list i): i is %g, and the list holds %d items, the first at 0."), At, Args[0]->AsArray().Num())
                                                           : FString(TEXT("(nth list i) takes a list and a whole number, or a row and the name of a field.")));
    }
    Out = Args[0]->AsArray()[static_cast<int32>(At)];
    return true;
}
} // namespace McpScript
