// Copyright (c) 2025 EngineWire Contributors
//
// The work an evaluation may do (McpDatalog.h FBudget), spent as a Reset or Apply runs: steps of work, facts derived
// and characters of new text. Past any of it every join stops where it is (a step, a tuple, a derived fact all answer
// "stop"), nothing more is put in a relation, an index or a delta, and Stopped() says why: a rule that derives without
// end, a join of everything with everything or a text that doubles each round ends at once. Every kind of work the
// evaluation does is spent, each weighed by its time against a tuple walked (McpDatalog.h JoinSteps, RoundSteps,
// InsertSteps, TextChars, CallSteps, ConvertSteps): each tuple walked (one a comparison's range or the view's exclusions
// then skip too), each literal tried, each operator applied, each join and each round begun, each tuple hashed into or
// out of a relation, a delta or an index (an index built whole the first time a join asks for it), each value interned,
// each sorted order built, each aggregate group looked up, each functor called, each number written as text or read
// back, and every pass over a text (copied, compared, hashed, cased, searched or matched) by its length. So the steps
// follow the time whatever the rules' shape: one fact a round, a scan its comparisons narrow, a join of everything, a
// long expression, a long text copied again and again; a budget of steps bounds the time of any rule. Contains and
// match run in linear time (Regex/McpDatalogRegex.h).

#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/Datalog/McpDatalogBuiltin.h"

namespace McpDatalog
{
void FEngine::BeginBudget()
{
	if (!StopWhy.IsEmpty())
	{
		PlanCache.Reset(); // a plan the last evaluation was stopped in is no plan
	}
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

bool FEngine::Walk(FRelation& Rel, const FRelation* Exclude, FMask Mask, const FTuple& Key, FMask Full, TFunctionRef<bool(const FTuple&)> Fn) const
{
	const auto Visit = [this, Exclude, &Fn](const FTuple& Tuple) { return Spend(1) && ((Exclude && Exclude->Contains(Tuple)) || Fn(Tuple)); };
	if (Mask == Full)
	{
		return !Rel.Contains(Key) || Visit(Key);
	}
	if (Mask == 0)
	{
		for (const FTuple& Tuple : Rel.All)
		{
			if (!Visit(Tuple))
			{
				return false;
			}
		}
		return true;
	}
	const FRelation::FBucket* Found = BucketOf(Rel, Mask, Key);
	for (int32 Index = 0; Found && Index < Found->Num(); ++Index)
	{
		if (!Visit((*Found)[Index]))
		{
			return false;
		}
	}
	return true;
}

const FRelation::FBucket* FEngine::BucketOf(FRelation& Rel, FMask Mask, const FTuple& Key) const
{
	// An index is spent before it is built (each tuple put in it), so none is built past the budget.
	if (!Rel.Index.Contains(Mask) && !Spend(InsertSteps * Rel.Num()))
	{
		return nullptr;
	}
	return Rel.Lookup(Mask, Key);
}

bool FEngine::Insert(FRelation& Rel, const FTuple& Tuple) const
{
	return Spend(InsertSteps * (1 + Rel.Index.Num())) && Rel.Add(Tuple);
}

bool FEngine::Erase(FRelation& Rel, const FTuple& Tuple) const
{
	if (!Spend(InsertSteps * (1 + Rel.Index.Num())))
	{
		return false;
	}
	int64 Scanned = 0;
	const bool bHad = Rel.Remove(Tuple, &Scanned);
	Spend(Scanned); // the bucket entries walked to find it in each index
	return bHad;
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
	// Each argument is copied in, each text read and made is a pass, and a number written as text or read back is a
	// conversion: a float's shortest text tries each count of digits until one reads back (FValue::ToString), about one
	// conversion for each character it comes to.
	const bool bToText = E.Code == EOp::ToString && Args.Num() == 1 && Args[0].IsNumeric();
	const bool bFromText = (E.Code == EOp::ToNumber || E.Code == EOp::ToFloat) && Args.Num() == 1 && Args[0].Type == EType::Symbol;
	const int64 Conversions = bToText && Args[0].Type == EType::Float ? FMath::Max(Made, 1) : bToText || bFromText ? 1 : 0;
	return Spend(CallSteps + Args.Num() + (Read + Made) / TextChars + Conversions * ConvertSteps) && bValue;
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
			const Regex::FRegex* Pattern = RegexFor(A);
			bHolds = Pattern && Regex::Matches(*Pattern, B.Text, Left.Steps);
		}
		return Left.Steps >= 0 || Stop(TEXT("steps"), Budget.Steps);
	}
	if (bTexts && !Spend(FMath::Min(A.Text.Len(), B.Text.Len()) / TextChars))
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

const Regex::FRegex* FEngine::RegexFor(const FValue& Pattern)
{
	// Each look-up hashes and compares the pattern's text (a pass over it), case for case: [a-z] is not [A-Z].
	Spend(Pattern.Text.Len() / TextChars);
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
	const TSharedPtr<const Regex::FRegex> Compiled = Regex::Compile(Pattern.Text, Why);
	// Each character is parsed into a node, and each state written out once.
	Spend(1 + 2 * int64(Pattern.Text.Len()) + (Compiled ? Compiled->Program.Num() : 0) / 8);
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
