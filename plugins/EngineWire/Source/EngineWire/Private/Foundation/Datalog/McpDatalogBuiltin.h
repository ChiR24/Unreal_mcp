// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Foundation/Datalog/McpDatalog.h"

// The pure parts of evaluating a program (McpDatalog.h), shared by planning, joins and evaluation.
namespace McpDatalog::Builtin
{
/** Adds the variables expression Expr of Rule reads to Out. */
void ExprVars(const FRule& Rule, int32 Expr, TArray<int32>& Out);
/** The variables a literal needs bound before it can run, and those it binds when it runs. */
void Needs(const FRule& Rule, const FLiteral& Literal, const TBitArray<>& Bound, TArray<int32>& OutNeeds, TArray<int32>& OutBinds);
/** The order values compare in: numbers and floats by value (a number against a float as a double), symbols by text,
 *  case for case, every number before every symbol; negative, zero or positive. */
int32 Compare(const FValue& A, const FValue& B);
/** A value as a condition: a non-empty symbol, a non-zero number. */
bool Truth(const FValue& V);
/** A binary operator (+ - * / % ^ band bor bxor land lor); false where it has no value (a division by zero,
 *  a symbol operand). */
bool Arith(EOp Op, const FValue& A, const FValue& B, FValue& Out);
/** A built-in functor (cat strlen substr lower upper ord to_string to_number to_unsigned to_float min max); false
 *  where it has no value. */
bool Intrinsic(EOp Name, TArrayView<const FValue> Args, FValue& Out);
/** The code of an operator's text (a binary operator, a built-in or @functor, a comparison or an aggregate); None
 *  when it names none. */
EOp CodeOf(const FString& Op);
} // namespace McpDatalog::Builtin
