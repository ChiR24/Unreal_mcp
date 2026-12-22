// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Foundation/Datalog/Souffle/McpSouffleAst.h"
#include "Foundation/Datalog/Souffle/McpSouffleLexer.h"

// The recursive-descent parser behind Parse (McpSouffleAst.h): the program and its checks (McpSouffleParser.cpp),
// statements (McpSouffleParseDirectives.cpp), rules and literals (McpSouffleParseRules.cpp), terms
// (McpSouffleParseTerms.cpp).
namespace McpDatalog::Souffle
{
class FSouffleParser
{
public:
	FSouffleParser(const TArray<FTok>& InToks, FProgram& InOut) : Toks(InToks), Program(InOut) {}
	bool Run(FString& OutError);
private:
	const TArray<FTok>& Toks;
	FProgram& Program;
	int32 At = 0;
	FString Error;
	// Each term, sign, group and aggregate body inside another is a call deeper here: refused past MaxDepth.
	static constexpr int32 MaxDepth = 500;
	int32 Nesting = 0;
	bool Deeper(TFunctionRef<bool()> Inner);
	// The literals copied to spell alternatives out, (a ; b), (c ; d) being four bodies: refused past MaxSpelled, as each
	// group of alternatives multiplies them.
	static constexpr int64 MaxSpelled = 100000;
	int64 Spelled = 0;
	bool Spell(int64 Literals);
	TMap<FString, EType> Aliases;
	const FTok& Peek(int32 Ahead = 0) const { return Toks[FMath::Min(At + Ahead, Toks.Num() - 1)]; }
	const FTok& Take() { return Toks[FMath::Min(At++, Toks.Num() - 1)]; }
	bool IsPunct(const TCHAR* P, int32 Ahead = 0) const { return Peek(Ahead).Kind == ETok::Punct && Peek(Ahead).Text == P; }
	bool IsIdent(const TCHAR* Word, int32 Ahead = 0) const { return Peek(Ahead).Kind == ETok::Ident && Peek(Ahead).Text == Word; }
	bool Fail(const FString& What);
	static FString Describe(const FTok& Tok);
	bool Expect(const TCHAR* P);
	bool Ident(FString& OutName);
	bool Type(EType& OutType);
	bool Statement();
	// .input a, b and .output a may carry Soufflé's IO options in parentheses; they name files, which an editor audit
	// never reads, so they are skipped.
	bool SkipOptions();
	bool Directive();
	TMap<FString, bool> Pending; // .input (true) and .output (false), applied once every .decl is read
	TMap<FString, int32> PendingLine;
	bool Atom(FString& OutRelation, TArray<FTerm>& OutArgs);
	bool Clause();
	// a, b ; c, (d ; e) as its alternatives in disjunctive normal form.
	bool Disjunction(TArray<TArray<FLiteral>>& OutAlternatives);
	bool Conjunction(TArray<TArray<FLiteral>>& OutAlternatives);
	// A '(' opens a group of literals when, at depth one, a ',' or ';' or a relation call comes before a comparison.
	bool LooksLikeGroup() const;
	static bool IsCompare(const FTok& Tok);
	bool Lit(FLiteral& Out);
	bool Aggregate(FTerm Result, FLiteral& Out);
	// Soufflé's precedence, loosest first: lor, land, bor, bxor, band, + -, * / %, ^ (right), unary -.
	bool Term(FTerm& Out) { return Deeper([this, &Out]() { return Binary(0, Out); }); }
	static int32 Level(const FTok& Tok);
	bool Binary(int32 MinLevel, FTerm& Out);
	bool Unary(FTerm& Out);
	bool Primary(FTerm& Out);
	bool Args(TArray<FTerm>& Out);
	// Every relation used is declared with its arity; .input and .output name declared relations.
	bool Check(FString& OutError);
};
} // namespace McpDatalog::Souffle
