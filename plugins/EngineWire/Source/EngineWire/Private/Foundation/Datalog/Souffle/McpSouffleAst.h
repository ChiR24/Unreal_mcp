// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// The Soufflé dialect of a Datalog program (McpSouffleParser.cpp), as parsed: declarations with column types, native
// functor declarations, facts and rules whose bodies hold atoms, negated atoms, comparisons, assignments and
// aggregates, and terms that are variables, constants, arithmetic and functor calls. The engine (McpDatalog.h) lowers
// it to its own rules.
namespace McpDatalog
{
namespace Souffle
{
enum class EType : uint8
{
    Symbol,
    Number,
    Float
};

struct FTerm
{
    enum class EKind : uint8
    {
        Variable, // Name
        Anonymous,
        Symbol,   // Text
        Number,   // Int
        Float,    // Real
        Call,     // Name (an intrinsic such as cat, or @name for a native functor), Args
        Binary,   // Name (+ - * / % ^ band bor bxor land lor), Args[0], Args[1]
        Negate    // Args[0]
    };
    EKind Kind = EKind::Anonymous;
    FString Name;
    FString Text;
    int64 Int = 0;
    double Real = 0.0;
    TArray<FTerm> Args;
    int32 Line = 0;
};

struct FLiteral
{
    enum class EKind : uint8
    {
        Atom,      // Relation(Args)
        Negated,   // !Relation(Args)
        Compare,   // Args[0] Op Args[1]; Op is = != < <= > >=
        Aggregate  // Args[0] = Op [Args[1]] : { Body }; Op is count sum min max mean
    };
    EKind Kind = EKind::Atom;
    FString Relation;
    FString Op;
    TArray<FTerm> Args;
    TArray<FLiteral> Body;
    int32 Line = 0;
};

struct FRule
{
    FString Head;
    TArray<FTerm> HeadArgs;
    TArray<FLiteral> Body; // empty: a fact
    int32 Line = 0;
};

struct FDecl
{
    FString Name;
    TArray<FString> Columns;
    TArray<EType> Types;
    bool bInput = false;
    bool bOutput = false;
    int32 Line = 0;
};

struct FFunctorDecl
{
    FString Name; // without the @
    TArray<EType> Params;
    EType Result = EType::Number;
    int32 Line = 0;
};

struct FProgram
{
    TArray<FDecl> Decls;
    TArray<FFunctorDecl> Functors;
    TArray<FRule> Rules;

    const FDecl* FindDecl(const FString& Name) const { return Decls.FindByPredicate([&Name](const FDecl& D) { return D.Name == Name; }); }
};

/** Source parsed; false with OutError as "line N: what" at the first problem. Every relation a rule uses must be
 *  declared, with the arity of its declaration. */
bool Parse(const FString& Source, FProgram& Out, FString& OutError);

const TCHAR* TypeName(EType Type);
} // namespace Souffle
} // namespace McpDatalog
