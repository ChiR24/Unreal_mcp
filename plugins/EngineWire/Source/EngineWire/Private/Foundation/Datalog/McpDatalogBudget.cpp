// Copyright (c) 2025 EngineWire Contributors
//
// The work an evaluation may do (McpDatalog.h FBudget), spent as a Reset or Apply runs: steps of join work, facts
// derived and characters of new text. Past any of it every join stops where it is (a step, a tuple, a derived fact
// all answer "stop"), so a rule that derives without end, a join of everything with everything or a text that doubles
// each round ends with Stopped() saying why. The comparisons whose cost grows with their texts (texts ordered,
// contains, match) spend it here too, contains and match in linear time (Regex/McpDatalogRegex.h).

#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/Datalog/McpDatalogBuiltin.h"

namespace McpDatalog
{
void FEngine::BeginBudget()
{
	Left.Steps = Budget.Steps;
	Left.Derived = Budget.Derived;
	Left.Text = Budget.Text;
	StopWhy.Reset();
}

bool FEngine::Stop(const TCHAR* What, int64 Of) const
{
	if (StopWhy.IsEmpty())
	{
		StopWhy = FString::Printf(TEXT("the evaluation went past its budget of %lld %s"), static_cast<int64>(Of), What);
	}
	Left.Steps = -1;
	return false;
}

bool FEngine::Spend(int64 Steps) const
{
	Left.Steps -= Steps;
	return Left.Steps >= 0 || Stop(TEXT("steps"), Budget.Steps);
}

bool FEngine::Derive() const
{
	--Left.Derived;
	return Left.Derived >= 0 ? Spend(1) : Stop(TEXT("derived facts"), Budget.Derived);
}

bool FEngine::Call(const FExpr& E, TArrayView<const FValue> Args, FValue& Out) const
{
	const FFunctor* Functor = E.Code == EOp::Functor ? Functors.Find(E.Op.Mid(1)) : nullptr;
	const bool bValue = E.Code == EOp::Functor ? Functor && (*Functor)(Args, Out) : Builtin::Intrinsic(E.Code, Args, Out);
	int64 Read = 0;
	int32 Longest = 0;
	for (const FValue& Arg : Args)
	{
		Read += Arg.Text.Len();
		Longest = FMath::Max(Longest, Arg.Text.Len());
	}
	const int32 Made = bValue && Out.Type == EType::Symbol ? Out.Text.Len() : 0;
	// Text longer than any it was made from is new: cat(x, x) again and again doubles without end.
	Left.Text -= FMath::Max(Made - Longest, 0);
	if (Left.Text < 0)
	{
		return Stop(TEXT("characters of new text"), Budget.Text);
	}
	return Spend(1 + (Read + Made) / 64) && bValue;
}

bool FEngine::Test(EOp Op, const FValue& A, const FValue& B, bool& bHolds)
{
	bHolds = false;
	const bool bTexts = A.Type == EType::Symbol && B.Type == EType::Symbol;
	if (Op == EOp::Contains || Op == EOp::NotContains || Op == EOp::Match || Op == EOp::NotMatch)
	{
		if (bTexts && (Op == EOp::Contains || Op == EOp::NotContains))
		{
			bHolds = Regex::Contains(B.Text, A.Text, Left.Steps);
		}
		else if (bTexts)
		{
			// Soufflé's match: the pattern (A) held to the whole of B. A pattern that does not compile matches nothing.
			const Regex::FRegex* Pattern = RegexFor(A.Text);
			bHolds = Pattern && Regex::Matches(*Pattern, B.Text, Left.Steps);
		}
		return Left.Steps >= 0 || Stop(TEXT("steps"), Budget.Steps);
	}
	if (bTexts && !Spend(FMath::Min(A.Text.Len(), B.Text.Len()) / 64))
	{
		return false;
	}
	const int32 C = Builtin::Compare(A, B);
	bHolds = Op == EOp::Eq ? C == 0 : Op == EOp::Ne ? C != 0 : Op == EOp::Lt ? C < 0 : Op == EOp::Le ? C <= 0 : Op == EOp::Gt ? C > 0 : C >= 0;
	// Numbers and symbols never compare as ordered.
	if (A.IsNumeric() != B.IsNumeric() && Op != EOp::Ne)
	{
		bHolds = false;
	}
	return true;
}

const Regex::FRegex* FEngine::RegexFor(const FString& Pattern)
{
	if (const TSharedPtr<const Regex::FRegex>* Known = Regexes.Find(Pattern))
	{
		return Known->Get();
	}
	// mcp-cap: bound Regexes (at most 64 compiled patterns kept: past it they are dropped and compiled again when met)
	if (Regexes.Num() >= 64)
	{
		Regexes.Reset();
	}
	FString Why;
	const TSharedPtr<const Regex::FRegex> Compiled = Regex::Compile(Pattern, Why);
	Spend(1 + (Pattern.Len() + (Compiled ? Compiled->Program.Num() : 0)) / 16);
	return Regexes.Add(Pattern, Compiled).Get();
}

FString FEngine::CheckPatterns(const FRule& Rule) const
{
	TArray<const FLiteral*> Literals;
	for (const FLiteral& Literal : Rule.Body)
	{
		Literals.Add(&Literal);
	}
	for (const FAggregate& Agg : Rule.Aggregates)
	{
		for (const FLiteral& Literal : Agg.Body)
		{
			Literals.Add(&Literal);
		}
	}
	for (const FLiteral* Literal : Literals)
	{
		const bool bMatch = Literal->Kind == FLiteral::EKind::Compare && (Literal->Code == EOp::Match || Literal->Code == EOp::NotMatch);
		const FExpr* Pattern = bMatch ? &Rule.Exprs[Literal->Left] : nullptr;
		if (!Pattern || Pattern->Kind != FExpr::EKind::Const || Values[Pattern->Id].Type != EType::Symbol)
		{
			continue;
		}
		FString Why;
		if (!Regex::Compile(Values[Pattern->Id].Text, Why))
		{
			return FString::Printf(TEXT("line %d: match's pattern \"%s\" is not taken: %s"), Rule.Line, *Values[Pattern->Id].Text.Left(80), *Why);
		}
	}
	return FString();
}
} // namespace McpDatalog
