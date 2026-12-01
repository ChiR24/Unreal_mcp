// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "Foundation/Solvers/Pratt/McpPrattLex.h"

// The parser behind McpPratt::Parse: assertions and their clauses in McpPratt.cpp, the value terms and the time windows
// in McpPrattTerm.cpp.
namespace McpPratt
{
namespace Detail
{
class FParser
{
public:
    TArray<FToken> Tokens;
    int32 Pos = 0;
    FString Error;

    /** or binds loosest, then and; both group left to right. */
    TSharedPtr<FNode> Expression(int32 MinPower);

    const FToken& Peek(int32 Ahead = 0) const { return Tokens[FMath::Min(Pos + Ahead, Tokens.Num() - 1)]; }
    bool Word(const TCHAR* Text) const { return Peek().Kind == EKind::Name && Peek().Value.Equals(Text, ESearchCase::IgnoreCase); }
    bool Symbol(const TCHAR* Text) const { return Peek().Kind == EKind::Symbol && Peek().Value == Text; }
    TSharedPtr<FNode> Fail(const FString& Expected);
    static TSharedPtr<FNode> Node(const FString& Op, const TArray<TSharedPtr<FNode>>& Args);

    TSharedPtr<FNode> Unary();
    TSharedPtr<FNode> Clause();
    TSharedPtr<FNode> Compared(const TSharedPtr<FNode>& Subject, const TCHAR* Comparison);
    TSharedPtr<FNode> Number();
    /** A name or a dotted path (Lamp.LightComponent.Intensity), or a number. */
    TSharedPtr<FNode> Operand();

    /** A value: sums and differences of products and quotients of numbers, reads (paths), the Play clock t, the
     *  functions abs floor ceil round min max, and parentheses (McpPrattTerm.cpp). */
    TSharedPtr<FNode> Term();
    /** at T: A, during A..B: A, eventually A..B: A, once the window's keyword is next before a number; null otherwise
     *  with no error (the keyword is then a name). */
    TSharedPtr<FNode> Window();

private:
    TSharedPtr<FNode> Product();
    TSharedPtr<FNode> Factor();
};
} // namespace Detail
} // namespace McpPratt
