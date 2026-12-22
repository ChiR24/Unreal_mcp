// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/Datalog/Souffle/McpSouffleAst.h"

// A Soufflé program lowered to the engine's rules (McpDatalog.h, McpSouffleAst.h): relations from .decl with their
// column types, an expression inside an atom turned into a fresh variable and an equality, aggregates into the rule's
// FAggregate list (McpSouffleLowering.cpp, McpSouffleLowerRules.cpp), and every variable and expression given a type
// (McpSouffleTypes.cpp: Soufflé's own check, symbols and numbers never mix, and a number goes into a float column only
// as that float). Facts written in the program become rules with no body.
namespace McpDatalog
{
struct FSouffleLowering
{
	FEngine& Engine;
	const Souffle::FProgram& Ast;
	TMap<FString, const Souffle::FFunctorDecl*> FunctorDecls;
	FString Error;

	// Per rule.
	FRule* Rule = nullptr;
	TMap<FString, int32> Vars;
	TArray<TOptional<EType>> VarTypes;
	int32 Line = 0;

	bool Fail(const FString& What);
	int32 Var(const FString& Name);
	int32 Fresh();
	bool SetType(int32 V, EType T, const FString& Where);
	int32 Const(const FValue& Value);
	/** An expression into Rule->Exprs; INDEX_NONE on error. Each operator applied to another's result is a call deeper
	 *  here and each time it is evaluated: refused past MaxNested. */
	static constexpr int32 MaxNested = 2000;
	int32 Nested = 0;
	int32 Expr(const Souffle::FTerm& Term);
	/** The type of an expression, once its variables' types are known; unset while some are not. */
	TOptional<EType> TypeOf(int32 Index);
	bool Atom(const FString& Relation, const TArray<Souffle::FTerm>& Args, bool bNegated, TArray<FLiteral>& Into);
	bool Body(const TArray<Souffle::FLiteral>& Literals, TArray<FLiteral>& Into, bool bInAggregate);
	/** Types every variable bound by an assignment or an aggregate, and checks each comparison; repeats until nothing
	 *  new is learned (an assignment may depend on another's variable). */
	bool Check();
	bool LowerRule(const Souffle::FRule& In);
	FString Run();

	static EType LowerType(Souffle::EType T);
	static const TCHAR* TypeName(EType T);
};
} // namespace McpDatalog
