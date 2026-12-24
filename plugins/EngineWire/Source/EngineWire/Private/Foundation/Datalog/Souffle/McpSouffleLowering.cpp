// Copyright (c) 2025 EngineWire Contributors
//
// Lowering a Soufflé program (McpSouffleLowering.h): variables, constants, expressions and atoms, the declarations
// registered as relations, and LoadSouffle.

#include "Foundation/Datalog/Souffle/McpSouffleLowering.h"
#include "Misc/ScopeExit.h"

namespace McpDatalog
{
bool FSouffleLowering::Fail(const FString& What)
{
	if (Error.IsEmpty())
	{
		Error = FString::Printf(TEXT("line %d: %s"), Line, *What);
	}
	return false;
}

int32 FSouffleLowering::Var(const FString& Name)
{
	if (const int32* Id = Vars.Find(Name))
	{
		return *Id;
	}
	VarTypes.AddDefaulted();
	return Vars.Add(Name, Rule->Vars++);
}

int32 FSouffleLowering::Fresh()
{
	VarTypes.AddDefaulted();
	return Rule->Vars++;
}

int32 FSouffleLowering::Const(const FValue& Value)
{
	FExpr& E = Rule->Exprs.AddDefaulted_GetRef();
	E.Kind = FExpr::EKind::Const;
	E.Id = Engine.Intern(Value);
	E.Type = Value.Type;
	return Rule->Exprs.Num() - 1;
}

int32 FSouffleLowering::Expr(const Souffle::FTerm& Term)
{
	++Nested;
	ON_SCOPE_EXIT { --Nested; };
	// mcp-cap: input (refused with the line and the limit)
	if (Nested > MaxNested)
	{
		Fail(FString::Printf(TEXT("an expression applies more than %d operators one on another"), MaxNested));
		return INDEX_NONE;
	}
	switch (Term.Kind)
	{
	case Souffle::FTerm::EKind::Variable:
	{
		FExpr E;
		E.Kind = FExpr::EKind::Var;
		E.Id = Var(Term.Name);
		return Rule->Exprs.Add(E);
	}
	case Souffle::FTerm::EKind::Anonymous:
		Fail(TEXT("_ stands for any value in an atom; it has no value inside an expression"));
		return INDEX_NONE;
	case Souffle::FTerm::EKind::Symbol: return Const(FValue::Symbol(Term.Text));
	case Souffle::FTerm::EKind::Number: return Const(FValue::Number(Term.Int));
	case Souffle::FTerm::EKind::Float: return Const(FValue::Float(Term.Real));
	case Souffle::FTerm::EKind::Negate:
	case Souffle::FTerm::EKind::Binary:
	case Souffle::FTerm::EKind::Call:
	{
		TArray<int32> Args;
		for (const Souffle::FTerm& Arg : Term.Args)
		{
			const int32 Index = Expr(Arg);
			if (Index == INDEX_NONE)
			{
				return INDEX_NONE;
			}
			Args.Add(Index);
		}
		FExpr E;
		E.Kind = Term.Kind == Souffle::FTerm::EKind::Negate ? FExpr::EKind::Negate : Term.Kind == Souffle::FTerm::EKind::Binary ? FExpr::EKind::Binary : FExpr::EKind::Call;
		E.Op = Term.Name;
		E.Args = MoveTemp(Args);
		if (E.Kind == FExpr::EKind::Call && E.Op.StartsWith(TEXT("@")))
		{
			const Souffle::FFunctorDecl* const* Decl = FunctorDecls.Find(E.Op.Mid(1));
			if (!Decl)
			{
				Fail(FString::Printf(TEXT("%s is not declared (.functor %s(...): type)"), *E.Op, *E.Op.Mid(1)));
				return INDEX_NONE;
			}
			if ((*Decl)->Params.Num() != E.Args.Num())
			{
				Fail(FString::Printf(TEXT("%s takes %d arguments, given %d"), *E.Op, (*Decl)->Params.Num(), E.Args.Num()));
				return INDEX_NONE;
			}
		}
		return Rule->Exprs.Add(MoveTemp(E));
	}
	}
	return INDEX_NONE;
}

bool FSouffleLowering::Atom(const FString& Relation, const TArray<Souffle::FTerm>& Args, bool bNegated, TArray<FLiteral>& Into)
{
	const int32 Rel = Engine.RelByName[Relation];
	const TArray<EType>& Types = Engine.Rels[Rel].Types;
	FLiteral Literal;
	Literal.Kind = FLiteral::EKind::Atom;
	Literal.Rel = Rel;
	Literal.bNegated = bNegated;
	TArray<FLiteral> After; // the equalities that stand for expressions in it
	for (int32 Col = 0; Col < Args.Num(); ++Col)
	{
		const Souffle::FTerm& Arg = Args[Col];
		FTerm& Term = Literal.Args.AddDefaulted_GetRef();
		const EType Want = Types[Col];
		switch (Arg.Kind)
		{
		case Souffle::FTerm::EKind::Anonymous:
			Term.Kind = FTerm::EKind::Any;
			break;
		case Souffle::FTerm::EKind::Variable:
			Term.Kind = FTerm::EKind::Var;
			Term.Id = Var(Arg.Name);
			if (!bNegated && !SetType(Term.Id, Want, Relation))
			{
				return false;
			}
			break;
		case Souffle::FTerm::EKind::Symbol:
		case Souffle::FTerm::EKind::Number:
		case Souffle::FTerm::EKind::Float:
		{
			FValue Value = Arg.Kind == Souffle::FTerm::EKind::Symbol ? FValue::Symbol(Arg.Text) : Arg.Kind == Souffle::FTerm::EKind::Number
				? FValue::Number(Arg.Int) : FValue::Float(Arg.Real);
			if (Want == EType::Float && Value.Type == EType::Number)
			{
				Value = FValue::Float(double(Value.Int));
			}
			if (Value.Type != Want)
			{
				return Fail(FString::Printf(TEXT("%s column %d is a %s, given %s"), *Relation, Col + 1, TypeName(Want), *Value.ToString()));
			}
			Term.Kind = FTerm::EKind::Const;
			Term.Id = Engine.Intern(Value);
			break;
		}
		default:
		{
			// An expression: a fresh variable in the atom, equal to it.
			const int32 Index = Expr(Arg);
			if (Index == INDEX_NONE)
			{
				return false;
			}
			const int32 V = Fresh();
			Term.Kind = FTerm::EKind::Var;
			Term.Id = V;
			if (!bNegated)
			{
				SetType(V, Want, Relation);
			}
			FExpr Left;
			Left.Kind = FExpr::EKind::Var;
			Left.Id = V;
			FLiteral Equal;
			Equal.Kind = FLiteral::EKind::Compare;
			Equal.Op = TEXT("=");
			Equal.Left = Rule->Exprs.Add(Left);
			Equal.Right = Index;
			After.Add(Equal);
			break;
		}
		}
	}
	Into.Add(MoveTemp(Literal));
	Into.Append(MoveTemp(After));
	return true;
}

FString FSouffleLowering::Run()
{
	for (const Souffle::FFunctorDecl& Decl : Ast.Functors)
	{
		if (!Engine.Functors.Contains(Decl.Name))
		{
			return FString::Printf(TEXT("line %d: @%s is declared but no native function was given for it"), Decl.Line, *Decl.Name);
		}
		FunctorDecls.Add(Decl.Name, &Decl);
	}
	for (const Souffle::FDecl& Decl : Ast.Decls)
	{
		// mcp-cap: input (refused with an error naming the limit)
		if (Decl.Columns.Num() > MaxArity)
		{
			return FString::Printf(TEXT("line %d: %s has %d columns; at most %d"), Decl.Line, *Decl.Name, Decl.Columns.Num(), MaxArity);
		}
		const int32 Rel = Engine.RelOf(Decl.Name, Decl.Columns.Num(), true);
		for (const Souffle::EType T : Decl.Types)
		{
			Engine.Rels[Rel].Types.Add(LowerType(T));
		}
		Engine.Rels[Rel].bShown = Decl.bOutput;
		Engine.bAnyShown |= Decl.bOutput;
		Engine.RelByName.Add(Decl.Name, Rel);
	}
	for (const Souffle::FRule& In : Ast.Rules)
	{
		if (!LowerRule(In))
		{
			return Error;
		}
	}
	return FString();
}

FString FEngine::LoadSouffle(const FString& Program, bool bDerive)
{
	Clear();
	Souffle::FProgram Ast;
	FString Error;
	if (!Souffle::Parse(Program, Ast, Error))
	{
		return Error;
	}
	FSouffleLowering Lowering{*this, Ast};
	Error = Lowering.Run();
	if (Error.IsEmpty())
	{
		Error = Stratify();
	}
	if (Error.IsEmpty())
	{
		Error = Prepare();
	}
	if (!Error.IsEmpty())
	{
		Clear();
		return Error;
	}
	if (bDerive)
	{
		FString Why; // the program's own facts derived under the budget set; Stopped() keeps why they stopped
		Reset(FFactSet(), Why);
	}
	return FString();
}
} // namespace McpDatalog
