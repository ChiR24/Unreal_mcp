#include "Domains/Scripts/McpScript.h"
#include "Domains/Scripts/Values/McpScriptForms.h"

#include "HAL/PlatformTime.h"

namespace McpScript
{
bool FRunner::Fail(int32 Line, const FString& Code, const FString& Message)
{
    if (bReturned)
    {
        return true; // a (return ...) inside the expression under way ended the script: what is left of it is not worked out
    }
    ErrorCode = Code;
    bOnlyRead = bReturning && (Code == TEXT("SCRIPT_VALUE") || Code == TEXT("SCRIPT_TYPE"));
    Error = Line > 0 ? FString::Printf(TEXT("Line %s: %s"), *LineOf(Line), *Message) : Message;
    return false;
}

bool FRunner::PlainLinesOver() const
{
    const double Now = FPlatformTime::Seconds() - 2.0;
    return Now > FMath::Max(Limits.DeadlineSeconds, LastStepAt) || Now > FMath::Max(PassStarted, LastStepAt) + Limits.HoldSeconds;
}

FString FRunner::Late() const
{
    return FPlatformTime::Seconds() > Limits.DeadlineSeconds
        ? FString::Printf(TEXT("the script ran past its deadline (deadlineMs, %.0f at most)"), MaxDeadlineMs)
        : FString::Printf(TEXT("the script held the editor for %.0f s working out values, with no call among them"), Limits.HoldSeconds);
}

bool FRunner::Run(const TArray<McpGraphCode::FSExpr>& Forms)
{
    // A pass after a wait starts again from the first form: its values are made again, and Memo answers what it met.
    AssertionsRun = 0;
    Next = 0;
    bReturned = false;
    Returned.Reset();
    Bound.Reset();
    Sizes.Reset();
    PassStarted = FPlatformTime::Seconds();
    LastStepAt = 0.0;
    return Stmts(Forms, 0, Forms.Num(), FNames());
}

bool FRunner::Stmts(const TArray<McpGraphCode::FSExpr>& Body, int32 From, int32 To, FNames Names, TSharedPtr<FJsonValue>* Value)
{
    for (int32 At = From; At < To && !bReturned; ++At)
    {
        // Every statement, not only every call: loops of plain statements must not hold the game thread past it either.
        if (PlainLinesOver())
        {
            Bound = MoveTemp(Names);
            return Fail(Body[At].Line, TEXT("SCRIPT_DEADLINE"), Late() +
                (Next < Memo.Num() ? TEXT(" going over the lines it ran before a step that answered later; nothing further ran.") : TEXT("; nothing further ran.")));
        }
        if (!(Value && At == To - 1 ? Eval(Body[At], Names, *Value) : Stmt(Body[At], Names)))
        {
            if (Bound.Num() == 0) // the innermost block first: its names hold those around it
            {
                Bound = MoveTemp(Names);
            }
            return false;
        }
    }
    return true;
}

// The value of a block: its last form's, after the statements before it.
bool FRunner::Block(const TArray<McpGraphCode::FSExpr>& Body, int32 From, int32 To, const FNames& Names, TSharedPtr<FJsonValue>& Out)
{
    return To - From == 1 ? Eval(Body[From], Names, Out) : Stmts(Body, From, To, Names, &Out);
}

// The forms McpScriptCheck.cpp accepted: their shapes are not checked again here.
bool FRunner::Stmt(const McpGraphCode::FSExpr& Form, FNames& Names)
{
    TSharedPtr<FJsonValue> Value;
    const TGuardValue<bool> Reads(bReturning, HeadIs(Form, TEXT("return")));
    if (HeadIs(Form, TEXT("let")))
    {
        return Let(Form, Names);
    }
    if (HeadIs(Form, TEXT("wait")))
    {
        return Idle(Form, Names);
    }
    if (HeadIs(Form, TEXT("for")))
    {
        const FOver To = Over(Form);
        if (!Eval(*To.List, Names, Value))
        {
            return false;
        }
        if (!Value.IsValid() || Value->Type != EJson::Array)
        {
            return Fail(Form.Line, TEXT("SCRIPT_TYPE"), FString::Printf(TEXT("(for %s ...) goes over a list, and this is %s."), *To.Item->Text, *WhatItIs(Value)));
        }
        for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
        {
            FNames Inner = Names;
            Inner.Add(To.Item->Text, Item);
            if (!Stmts(*To.Body, To.From, To.Body->Num(), MoveTemp(Inner)))
            {
                return false;
            }
            if (bReturned)
            {
                break;
            }
        }
        return true;
    }
    if (HeadIs(Form, TEXT("if")))
    {
        if (!Eval(Form.Items[1], Names, Value))
        {
            return false;
        }
        const bool bElse = Form.Items.Num() > 3 && HeadIs(Form.Items.Last(), TEXT("else"));
        if (IsTrue(Value))
        {
            return Stmts(Form.Items, 2, Form.Items.Num() - (bElse ? 1 : 0), Names);
        }
        return !bElse || Stmts(Form.Items.Last().Items, 1, Form.Items.Last().Items.Num(), Names);
    }
    if (HeadIs(Form, TEXT("expect")))
    {
        if (!Expect(Form, Names)) return false;
        ++AssertionsRun; return true;
    }
    if (HeadIs(Form, TEXT("return")))
    {
        if (Form.Items.Num() == 2 && !Eval(Form.Items[1], Names, Value))
        {
            return false;
        }
        if (!bReturned) // else by one inside this one's value, which ended the script first
        {
            Returned = Value.IsValid() ? Value : MakeShared<FJsonValueNull>();
            bReturned = true;
        }
        return true;
    }
    return Eval(Form, Names, Value);
}

bool FRunner::Work(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out)
{
    using McpGraphCode::FSExpr;
    if (bReturned)
    {
        return true; // as in Fail
    }
    if (Expr.Type != FSExpr::EType::List)
    {
        FString Why;
        if (!EvalAtom(Expr, Names, Out, Why))
        {
            Out = Expr.Type == FSExpr::EType::Symbol ? Unsent(Expr.Text, Names) : nullptr;
        }
        return Out.IsValid() || Fail(Expr.Line, TEXT("SCRIPT_VALUE"), Why);
    }
    if (IsCall(Expr) || IsPathOff(Expr) || HeadIs(Expr, TEXT("try")))
    {
        return IsCall(Expr) ? Call(Expr, Names, Out) : IsPathOff(Expr) ? PathOff(Expr, Names, Out) : Try(Expr, Names, Out);
    }
    if (Expr.Items.Num() == 0 || Expr.Items[0].Type != FSExpr::EType::Symbol)
    {
        return Fail(Expr.Line, TEXT("SCRIPT_INVALID"), TEXT("a list that is not a call or a form is not an expression."));
    }
    // (if cond a stmt ... b) as a value: cond judged as the statement (if ...) judges it, and only the side it picks evaluated.
    if (HeadIs(Expr, TEXT("if")))
    {
        const bool bElse = HeadIs(Expr.Items.Last(), TEXT("else"));
        const TArray<FSExpr>& Other = bElse ? Expr.Items.Last().Items : Expr.Items;
        return Eval(Expr.Items[1], Names, Out) && (IsTrue(Out) ? Block(Expr.Items, 2, bElse ? Expr.Items.Num() - 1 : 3, Names, Out)
                                                               : Block(Other, bElse ? 1 : 3, Other.Num(), Names, Out));
    }
    if (HeadIs(Expr, TEXT("map")) || HeadIs(Expr, TEXT("filter")) || HeadIs(Expr, TEXT("for")))
    {
        return Each(Expr, Names, Out);
    }
    if (HeadIs(Expr, TEXT("let")))
    {
        FNames Inner = Names;
        return Let(Expr, Inner, &Out);
    }
    TArray<TSharedPtr<FJsonValue>> Args;
    const bool bShortCircuit = HeadIs(Expr, TEXT("and")) || HeadIs(Expr, TEXT("or"));
    for (int32 At = 1; At < Expr.Items.Num(); ++At)
    {
        // (and a b ...) / (or a b ...) stop at the first value that decides them.
        if (bShortCircuit && At >= 2 && IsTrue(Args.Last()) != HeadIs(Expr, TEXT("and")))
        {
            Out = MakeShared<FJsonValueBoolean>(IsTrue(Args.Last()));
            return true;
        }
        if (!(HeadIs(Expr, TEXT("obj")) && At % 2 == 1) && !Eval(Expr.Items[At], Names, Args.AddDefaulted_GetRef()))
        {
            return false;
        }
    }
    if (bReturned)
    {
        return true;
    }
    const FString& Head = Expr.Items[0].Text;
    if (bShortCircuit || HeadIs(Expr, TEXT("not")))
    {
        Out = MakeShared<FJsonValueBoolean>(bShortCircuit ? IsTrue(Args.Last()) : !IsTrue(Args[0]));
        return true;
    }
    if (HeadIs(Expr, TEXT("list")) || HeadIs(Expr, TEXT("obj")))
    {
        // Counted whole, a value used twice counted twice: a few lines of (let b (list a a)) built one that no walk of
        // it (==, the reply, a call's validation) would finish.
        int64 Nodes = 1;
        for (const TSharedPtr<FJsonValue>& Arg : Args)
        {
            Nodes += SizeOf(Arg);
        }
        if (Nodes > MaxValueNodes)
        {
            return Fail(Expr.Line, TEXT("SCRIPT_BUDGET"), ValueTooBig());
        }
        if (HeadIs(Expr, TEXT("list")))
        {
            Out = MakeShared<FJsonValueArray>(Args);
        }
        else
        {
            TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
            for (int32 Index = 0; Index < Args.Num(); ++Index)
            {
                Object->SetField(Expr.Items[1 + Index * 2].Text.Mid(1), Args[Index]);
            }
            Out = MakeShared<FJsonValueObject>(Object);
        }
        Sizes.Add(Out, Nodes);
        return true;
    }
    using FPick = bool (FRunner::*)(const FSExpr&, const TArray<TSharedPtr<FJsonValue>>&, TSharedPtr<FJsonValue>&);
    static const TPair<const TCHAR*, FPick> Picks[] = {{TEXT("range"), &FRunner::Range}, {TEXT("nth"), &FRunner::Nth}, {TEXT("get"), &FRunner::Nth}, {TEXT("len"), &FRunner::Len},
                                                       {TEXT("contains"), &FRunner::Contains}, {TEXT("split"), &FRunner::Split}};
    for (const TPair<const TCHAR*, FPick>& Pick : Picks)
    {
        if (HeadIs(Expr, Pick.Key)) return (this->*Pick.Value)(Expr, Args, Out);
    }
    if (FigureArgs(Expr).Y > 0) return Figure(Expr, Args, Out);
    if (!IsOperator(Expr) || Args.Num() == 0)
    {
        return Fail(Expr.Line, TEXT("SCRIPT_INVALID"), FString::Printf(TEXT("(%s ...) is not an expression."), *Head));
    }
    return Fold(Expr, Args, Out);
}
} // namespace McpScript
