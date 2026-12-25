#include "Domains/Scripts/McpScript.h"

#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"

namespace McpScript
{
bool FRunner::Fail(int32 Line, const FString& Code, const FString& Message)
{
    ErrorCode = Code;
    bOnlyRead = bReturning && (Code == TEXT("SCRIPT_VALUE") || Code == TEXT("SCRIPT_TYPE"));
    Error = Line > 0 ? FString::Printf(TEXT("Line %d: %s"), Line, *Message) : Message;
    return false;
}

bool FRunner::PlainLinesOver() const
{
    return FPlatformTime::Seconds() > StopAt() + 2.0;
}

FString FRunner::Late() const
{
    return FPlatformTime::Seconds() > Limits.DeadlineSeconds
        ? FString::Printf(TEXT("the script ran past its deadline (deadlineMs, %.0f at most)"), MaxDeadlineMs)
        : FString::Printf(TEXT("the script held the editor for %.0f s, all it may in one run (waiting for a step that answers later does not count)"), Limits.HoldSeconds);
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
    const bool bRan = Stmts(Forms, 0, FNames());
    HeldSeconds += FPlatformTime::Seconds() - PassStarted;
    return bRan;
}

bool FRunner::Stmts(const TArray<McpGraphCode::FSExpr>& Body, int32 From, FNames Names)
{
    for (int32 At = From; At < Body.Num() && !bReturned; ++At)
    {
        // Every statement, not only every call: loops of plain statements must not hold the game thread past it either.
        if (PlainLinesOver())
        {
            Bound = MoveTemp(Names);
            return Fail(Body[At].Line, TEXT("SCRIPT_DEADLINE"), Late() +
                (Next < Memo.Num() ? TEXT(" going over the lines it ran before a step that answered later; nothing further ran.") : TEXT("; nothing further ran.")));
        }
        if (!Stmt(Body[At], Names))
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

// The forms McpScriptCheck.cpp accepted: their shapes are not checked again here.
bool FRunner::Stmt(const McpGraphCode::FSExpr& Form, FNames& Names)
{
    TSharedPtr<FJsonValue> Value;
    const TGuardValue<bool> Reads(bReturning, HeadIs(Form, TEXT("return")));
    if (HeadIs(Form, TEXT("let")))
    {
        if (!Eval(Form.Items[2], Names, Value))
        {
            return false;
        }
        Names.Add(Form.Items[1].Text, Value);
        return true;
    }
    if (HeadIs(Form, TEXT("for")))
    {
        if (!Eval(Form.Items[2], Names, Value))
        {
            return false;
        }
        if (!Value.IsValid() || Value->Type != EJson::Array)
        {
            return Fail(Form.Line, TEXT("SCRIPT_TYPE"), FString::Printf(TEXT("(for %s ...) goes over a list, and this value is not one."), *Form.Items[1].Text));
        }
        for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
        {
            FNames Inner = Names;
            Inner.Add(Form.Items[1].Text, Item);
            if (!Stmts(Form.Items, 3, Inner))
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
            return Stmts(TArray<McpGraphCode::FSExpr>(Form.Items.GetData(), Form.Items.Num() - (bElse ? 1 : 0)), 2, Names);
        }
        return !bElse || Stmts(Form.Items.Last().Items, 1, Names);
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
        Returned = Value.IsValid() ? Value : MakeShared<FJsonValueNull>();
        bReturned = true;
        return true;
    }
    return Eval(Form, Names, Value);
}

bool FRunner::Work(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out)
{
    using McpGraphCode::FSExpr;
    if (Expr.Type != FSExpr::EType::List)
    {
        FString Why;
        if (!EvalAtom(Expr, Names, Out, Why))
        {
            Out = Expr.Type == FSExpr::EType::Symbol ? Unsent(Expr.Text, Names) : nullptr;
        }
        return Out.IsValid() || Fail(Expr.Line, TEXT("SCRIPT_VALUE"), Why);
    }
    if (IsCall(Expr) || HeadIs(Expr, TEXT("try")))
    {
        return IsCall(Expr) ? Call(Expr, Names, Out) : Try(Expr, Names, Out);
    }
    if (Expr.Items.Num() == 0 || Expr.Items[0].Type != FSExpr::EType::Symbol)
    {
        return Fail(Expr.Line, TEXT("SCRIPT_INVALID"), TEXT("a list that is not a call or a form is not an expression."));
    }
    // (if cond a b) as a value: cond judged as the statement (if ...) judges it, and only the value it picks evaluated.
    if (HeadIs(Expr, TEXT("if")))
    {
        return Eval(Expr.Items[1], Names, Out) && Eval(Expr.Items[IsTrue(Out) ? 2 : 3], Names, Out);
    }
    // (map item list stmt ... value) collects a list: a loop's lets bind nothing outside it, so none could gather one. What
    // an item takes before its value (set a sound, measure it) goes before it. (filter item list cond) keeps the items cond holds for.
    const bool bFilter = HeadIs(Expr, TEXT("filter"));
    if (bFilter || HeadIs(Expr, TEXT("map")))
    {
        TSharedPtr<FJsonValue> Over;
        if (!Eval(Expr.Items[2], Names, Over))
        {
            return false;
        }
        if (!Over.IsValid() || Over->Type != EJson::Array)
        {
            return Fail(Expr.Line, TEXT("SCRIPT_TYPE"), FString::Printf(TEXT("(%s %s ...) goes over a list, and this value is not one."), *Expr.Items[0].Text, *Expr.Items[1].Text));
        }
        TArray<TSharedPtr<FJsonValue>> Made;
        // A run that stops in a later turn still tells what the finished ones gave: minutes of measuring were lost with it.
        ON_SCOPE_EXIT { if (!ErrorCode.IsEmpty() && Made.Num() > 0) { Gathered = Made; } };
        int64 Nodes = 1;
        for (const TSharedPtr<FJsonValue>& Item : Over->AsArray())
        {
            FNames Inner = Names;
            Inner.Add(Expr.Items[1].Text, Item);
            for (int32 At = 3; At < Expr.Items.Num() - 1 && !bReturned; ++At)
            {
                if (!Stmt(Expr.Items[At], Inner))
                {
                    return false;
                }
            }
            if (bReturned)
            {
                break;
            }
            TSharedPtr<FJsonValue> Value;
            if (!Eval(Expr.Items.Last(), Inner, Value))
            {
                return false;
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
    if (HeadIs(Expr, TEXT("range")) || HeadIs(Expr, TEXT("nth")) || HeadIs(Expr, TEXT("len")) || HeadIs(Expr, TEXT("contains")))
    {
        return HeadIs(Expr, TEXT("range")) ? Range(Expr, Args, Out) : HeadIs(Expr, TEXT("nth")) ? Nth(Expr, Args, Out) : HeadIs(Expr, TEXT("len")) ? Len(Expr, Args, Out) : Contains(Expr, Args, Out);
    }
    if (!IsOperator(Expr) || Args.Num() < 2)
    {
        return Fail(Expr.Line, TEXT("SCRIPT_INVALID"), FString::Printf(TEXT("(%s ...) is not an expression."), *Head));
    }
    return Fold(Expr, Args, Out);
}
} // namespace McpScript
