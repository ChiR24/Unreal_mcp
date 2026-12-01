// Copyright (c) 2025 EngineWire Contributors
//
// The value terms of an assertion (S.Ammo == S.Magazine - 1, S.Frame in floor(t * 60) - 3 .. floor(t * 60)) and the time
// windows a Play test judges them over (at 1.5: ..., during 1..3: ..., eventually 1..2: ...). Precedence, loosest first:
// + and -, then * and /, then a number, a read, t, a function call or a parenthesized term.

#include "Foundation/Solvers/Pratt/McpPrattParser.h"

#include "Algo/Find.h"

namespace McpPratt
{
namespace Detail
{
namespace
{
const TCHAR* const Functions[] = {TEXT("abs"), TEXT("floor"), TEXT("ceil"), TEXT("round"), TEXT("min"), TEXT("max")};

int32 Arity(const FString& Function)
{
    return Function == TEXT("min") || Function == TEXT("max") ? 2 : 1;
}
} // namespace

TSharedPtr<FNode> FParser::Term()
{
    TSharedPtr<FNode> Left = Product();
    while (Left)
    {
        // t -1 lexes as t and the number -1: a sign written against its number still subtracts.
        const bool bSigned = Peek().Kind == EKind::Number && Peek().Value.StartsWith(TEXT("-"));
        if (!bSigned && !Symbol(TEXT("+")) && !Symbol(TEXT("-")))
        {
            return Left;
        }
        const FString Op = bSigned ? TEXT("+") : Peek().Value;
        Pos += bSigned ? 0 : 1;
        TSharedPtr<FNode> Right = Product();
        Left = Right ? Node(Op, {Left, Right}) : nullptr;
    }
    return Left;
}

TSharedPtr<FNode> FParser::Product()
{
    TSharedPtr<FNode> Left = Factor();
    // A lone / lexes as a name (it starts asset paths).
    while (Left && (Symbol(TEXT("*")) || (Peek().Kind == EKind::Name && Peek().Value == TEXT("/"))))
    {
        const FString Op = Peek().Value;
        ++Pos;
        TSharedPtr<FNode> Right = Factor();
        Left = Right ? Node(Op, {Left, Right}) : nullptr;
    }
    return Left;
}

TSharedPtr<FNode> FParser::Factor()
{
    if (Symbol(TEXT("(")))
    {
        ++Pos;
        TSharedPtr<FNode> Inner = Term();
        if (Inner && !Symbol(TEXT(")")))
        {
            return Fail(TEXT("')' closing the term"));
        }
        Pos += Inner ? 1 : 0;
        return Inner;
    }
    const TCHAR* const* Function = Peek().Kind == EKind::Name && Peek(1).Kind == EKind::Symbol && Peek(1).Value == TEXT("(")
        ? Algo::FindByPredicate(Functions, [this](const TCHAR* Name) { return Peek().Value.Equals(Name, ESearchCase::IgnoreCase); })
        : nullptr;
    if (!Function)
    {
        return Operand();
    }
    Pos += 2;
    TArray<TSharedPtr<FNode>> Args;
    for (int32 Index = 0; Index < Arity(*Function); ++Index)
    {
        if (Index > 0 && !Symbol(TEXT(",")))
        {
            return Fail(FString::Printf(TEXT("',' and the second value of %s"), *Function));
        }
        Pos += Index > 0 ? 1 : 0;
        TSharedPtr<FNode> Arg = Term();
        if (!Arg)
        {
            return nullptr;
        }
        Args.Add(Arg);
    }
    if (!Symbol(TEXT(")")))
    {
        return Fail(FString::Printf(TEXT("')' closing %s"), *Function));
    }
    ++Pos;
    return Node(*Function, Args);
}

TSharedPtr<FNode> FParser::Window()
{
    const FString Op = Word(TEXT("at")) ? TEXT("at") : Word(TEXT("during")) ? TEXT("during") : TEXT("eventually");
    ++Pos;
    TSharedPtr<FNode> From = Number();
    TSharedPtr<FNode> To = From;
    if (From && Op != TEXT("at"))
    {
        if (!Symbol(TEXT("..")))
        {
            return Fail(FString::Printf(TEXT("'..' and the end of the %s window, in seconds of Play"), *Op));
        }
        ++Pos;
        To = Number();
    }
    if (!To)
    {
        return nullptr;
    }
    if (To->Number < From->Number)
    {
        return Fail(FString::Printf(TEXT("a window that ends after it begins (%g..%g)"), From->Number, To->Number));
    }
    if (!Symbol(TEXT(":")))
    {
        return Fail(TEXT("':' before what the window judges"));
    }
    ++Pos;
    TSharedPtr<FNode> Inner = Unary();
    return Inner ? Node(Op, {From, To, Inner}) : nullptr;
}
} // namespace Detail
} // namespace McpPratt
