#include "Domains/Scripts/McpScript.h"

#include "Domains/Debug/Contracts/McpContracts.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/Solvers/McpPratt.h"
#include "HAL/PlatformTime.h"

namespace McpScript
{
using McpGraphCode::FSExpr;

namespace ScriptRunParts
{
constexpr int32 MaxRange = 1000;
constexpr int32 MaxValueNodes = 1000000;
} // namespace ScriptRunParts

bool FRunner::Fail(int32 Line, const FString& Code, const FString& Message)
{
    ErrorCode = Code;
    Error = Line > 0 ? FString::Printf(TEXT("Line %d: %s"), Line, *Message) : Message;
    return false;
}

bool FRunner::Run(const TArray<McpGraphCode::FSExpr>& Forms)
{
    // A pass after a wait starts again from the first form: its values are made again, and Memo answers what it met.
    Next = 0;
    bReturned = false;
    Returned.Reset();
    Sizes.Reset();
    return Stmts(Forms, 0, FNames());
}

bool FRunner::Stmts(const TArray<McpGraphCode::FSExpr>& Body, int32 From, FNames Names)
{
    for (int32 At = From; At < Body.Num() && !bReturned; ++At)
    {
        // Every statement, not only every call: loops of plain statements must not hold the game thread past it either.
        if (FPlatformTime::Seconds() > Limits.DeadlineSeconds)
        {
            return Fail(Body[At].Line, TEXT("SCRIPT_DEADLINE"), Next < Memo.Num()
                ? TEXT("the script ran past its deadline (deadlineMs) going over the lines it ran before a step that answered later; nothing further ran.")
                : TEXT("the script ran past its deadline (deadlineMs); nothing further ran."));
        }
        if (!Stmt(Body[At], Names))
        {
            return false;
        }
    }
    return true;
}

// The forms McpScriptCheck.cpp accepted: their shapes are not checked again here.
bool FRunner::Stmt(const McpGraphCode::FSExpr& Form, FNames& Names)
{
    TSharedPtr<FJsonValue> Value;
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
        // Judged now, in execute's expect language; anything but ok stops the script, which then rolls back.
        TSharedPtr<McpPratt::FNode> Root;
        FString Why;
        if (!Eval(Form.Items[1], Names, Value))
        {
            return false;
        }
        const FString Assertion = Value.IsValid() && Value->Type == EJson::String ? Value->AsString() : FString();
        if (Assertion.IsEmpty() || !McpPratt::Parse(Assertion, Root, Why))
        {
            return Fail(Form.Line, TEXT("SCRIPT_INVALID"), Assertion.IsEmpty() ? FString(TEXT("(expect ...) takes assertion text.")) : FString::Printf(TEXT("'%s': %s"), *Assertion, *Why));
        }
        TSharedPtr<FJsonValue> Held; // judged when first met: in a pass after a wait, later steps may have changed what it read
        if (Recall(Held))
        {
            return true;
        }
        const McpContracts::FVerdict Verdict = McpContracts::Judge(Root, McpHandlerUtils::GetPlayOrEditorWorld(), nullptr);
        return Verdict.Verdict == TEXT("ok") ? Remember(nullptr) :
               Fail(Form.Line, TEXT("EXPECTATION_FAILED"), FString::Printf(TEXT("expected '%s': %s (%s)."), *Assertion, *Verdict.Verdict, *Verdict.Actual));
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

bool FRunner::Eval(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out)
{
    using namespace ScriptRunParts;
    if (Expr.Type != FSExpr::EType::List)
    {
        FString Why;
        return EvalAtom(Expr, Names, Out, Why) || Fail(Expr.Line, TEXT("SCRIPT_VALUE"), Why);
    }
    if (IsCall(Expr))
    {
        return Call(Expr, Names, Out);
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
    // (map item list value) collects a list: a loop's lets bind nothing outside it, so none could gather one.
    if (HeadIs(Expr, TEXT("map")))
    {
        TSharedPtr<FJsonValue> Over;
        if (!Eval(Expr.Items[2], Names, Over))
        {
            return false;
        }
        if (!Over.IsValid() || Over->Type != EJson::Array)
        {
            return Fail(Expr.Line, TEXT("SCRIPT_TYPE"), FString::Printf(TEXT("(map %s ...) goes over a list, and this value is not one."), *Expr.Items[1].Text));
        }
        TArray<TSharedPtr<FJsonValue>> Made;
        int64 Nodes = 1;
        for (const TSharedPtr<FJsonValue>& Item : Over->AsArray())
        {
            FNames Inner = Names;
            Inner.Add(Expr.Items[1].Text, Item);
            if (!Eval(Expr.Items[3], Inner, Made.AddDefaulted_GetRef()))
            {
                return false;
            }
            if ((Nodes += SizeOf(Made.Last())) > MaxValueNodes)
            {
                return Fail(Expr.Line, TEXT("SCRIPT_BUDGET"), FString::Printf(TEXT("the value would hold over %d items, a value used twice counting twice."), MaxValueNodes));
            }
        }
        Out = MakeShared<FJsonValueArray>(Made);
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Args;
    const bool bShortCircuit = HeadIs(Expr, TEXT("and")) || HeadIs(Expr, TEXT("or"));
    for (int32 At = 1; At < Expr.Items.Num(); ++At)
    {
        // (and a b) / (or a b) stop at the first value that decides them.
        if (bShortCircuit && At == 2 && IsTrue(Args[0]) != HeadIs(Expr, TEXT("and")))
        {
            Out = MakeShared<FJsonValueBoolean>(IsTrue(Args[0]));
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
            return Fail(Expr.Line, TEXT("SCRIPT_BUDGET"), FString::Printf(TEXT("the value would hold over %d items, a value used twice counting twice."), MaxValueNodes));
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
    if (HeadIs(Expr, TEXT("range")))
    {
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
    if (!IsOperator(Expr) || Args.Num() != 2)
    {
        return Fail(Expr.Line, TEXT("SCRIPT_INVALID"), FString::Printf(TEXT("(%s ...) is not an expression."), *Head));
    }
    Out = Apply(Head, Args[0], Args[1]);
    return Out.IsValid() || Fail(Expr.Line, TEXT("SCRIPT_TYPE"), FString::Printf(TEXT("(%s a b) takes two numbers here (+ also joins text; / never divides by 0)."), *Head));
}
} // namespace McpScript
