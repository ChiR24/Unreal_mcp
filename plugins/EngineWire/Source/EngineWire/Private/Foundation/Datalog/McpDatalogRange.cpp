// Copyright (c) 2025 EngineWire Contributors
//
// Range scans (McpDatalog.h): a positive atom whose free column a comparison of the body bounds (x > e, x < e with e
// bound) walks only the tuples of that column's range, as an ordered index answers an inequality join, instead of the
// whole bucket its bound columns select. Each (bound columns, range column) order is the relation's tuples grouped by
// the bound columns and sorted by the range column in the order comparisons use (Builtin::Compare), built when a second
// scan asks for it and rebuilt only after the relation changes. Only relations of lower strata are scanned this way:
// they hold still while a stratum is evaluated, so an order is built once and read many times. The budget is spent on
// every tuple walked (one outside the bounds too), on each order built (each tuple put in it, each comparison of its
// sort) and on each comparison of a bisection, a comparison of texts by their length.

#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/Datalog/McpDatalogBuiltin.h"

namespace McpDatalog
{
namespace
{
constexpr int32 MinRangeScan = 24; // a bucket of fewer tuples is walked whole
}

void FEngine::RangeHints(FRule& Rule)
{
	Rule.Ranges.Reset();
	for (const FLiteral& Literal : Rule.Body)
	{
		const bool bLess = Literal.Code == EOp::Lt || Literal.Code == EOp::Le;
		const bool bMore = Literal.Code == EOp::Gt || Literal.Code == EOp::Ge;
		if (Literal.Kind != FLiteral::EKind::Compare || (!bLess && !bMore))
		{
			continue;
		}
		if (Rule.Exprs[Literal.Left].Kind == FExpr::EKind::Var)
		{
			Rule.Ranges.Add({Rule.Exprs[Literal.Left].Id, Literal.Right, bMore});
		}
		if (Rule.Exprs[Literal.Right].Kind == FExpr::EKind::Var)
		{
			Rule.Ranges.Add({Rule.Exprs[Literal.Right].Id, Literal.Left, bLess});
		}
	}
}

bool FEngine::Scan(const FRule& Rule, const TArray<FLiteral>& Body, const FLiteral& Literal, const FBinding& Binding, FMask Mask, const FTuple& Key,
	FMask Full, EView View, TFunctionRef<bool(const FTuple&)> Fn)
{
	const FSource Source = SourceOf(Literal.Rel, View);
	// Worth it only where the rule has a bound to use and the bucket the bound columns select is more than a few tuples.
	const FRelation::FBucket* Bucket = nullptr;
	bool bLarge = false;
	if (&Body == &Rule.Body && Rule.Ranges.Num() > 0 && Mask != Full)
	{
		Bucket = Mask != 0 ? BucketOf(*Source.Base, Mask, Key) : nullptr;
		bLarge = (Mask == 0 ? Source.Base->Num() : Bucket ? Bucket->Num() : 0) >= MinRangeScan;
	}
	// Each free column's tightest bound each way, from the comparisons on its variable that can be evaluated now.
	struct FRange
	{
		int32 Col = 0;
		bool bLo = false, bHi = false;
		FValue Lo, Hi;
	};
	TArray<FRange, TInlineAllocator<4>> Ranges;
	for (int32 Col = 0; bLarge && Col < Literal.Args.Num(); ++Col)
	{
		const FTerm& Term = Literal.Args[Col];
		if (Term.Kind != FTerm::EKind::Var || Binding[Term.Id] != INDEX_NONE)
		{
			continue;
		}
		FRange Range;
		Range.Col = Col;
		for (const FRule::FRangeHint& Hint : Rule.Ranges)
		{
			FValue Scratch;
			const FValue* Bound = Hint.Var == Term.Id ? Ref(Rule, Hint.Other, Binding, Scratch) : nullptr;
			if (Bound && Hint.bLower && (!Range.bLo || Builtin::Compare(*Bound, Range.Lo) > 0))
			{
				Range.Lo = *Bound;
				Range.bLo = true;
			}
			else if (Bound && !Hint.bLower && (!Range.bHi || Builtin::Compare(*Bound, Range.Hi) < 0))
			{
				Range.Hi = *Bound;
				Range.bHi = true;
			}
		}
		if (Range.bLo || Range.bHi)
		{
			Ranges.Add(MoveTemp(Range));
		}
	}
	// Of the orders already built for a bounded column, the one whose range holds the fewest tuples. Only a lower
	// stratum's relation, which holds still while this stratum runs, is read through an order.
	TSharedPtr<FRelation::FSorted> Best; // held while walked: a rebuild replaces the map's entry, never this one
	const TArray<FTuple>* Run = nullptr;
	int32 From = 0, To = 0;
	const bool bStill = Rels[Literal.Rel].Stratum != Rule.Stratum;
	for (const FRange& Range : bStill ? TArrayView<const FRange>(Ranges) : TArrayView<const FRange>())
	{
		TSharedPtr<FRelation::FSorted>& Entry = Source.Base->Sorted.Map.FindOrAdd(uint32(Mask) | (uint32(Range.Col) << 16));
		if (!Entry || Entry->Version != Source.Base->Version)
		{
			Entry = MakeShared<FRelation::FSorted>();
			Entry->Version = Source.Base->Version;
			continue; // asked once: walked whole this time
		}
		if (!Entry->bBuilt)
		{
			if (!Spend(InsertSteps * Source.Base->Num()))
			{
				return false; // each tuple put in the order: spent before it is built, so none is left half built
			}
			Entry = MakeShared<FRelation::FSorted>(); // a fresh one: a scan further out may hold the old
			Entry->Version = Source.Base->Version;
			Entry->bBuilt = true;
			const int32 Col = Range.Col;
			for (const FTuple& Tuple : Source.Base->All)
			{
				Entry->Buckets.FindOrAdd(FRelation::KeyOf(Tuple, Mask)).Add(Tuple);
			}
			int64 Compared = 0;
			for (TPair<FTuple, TArray<FTuple>>& Each : Entry->Buckets)
			{
				Each.Value.Sort([this, Col, &Compared](const FTuple& A, const FTuple& B)
				{
					const FValue& X = Values[A.V[Col]];
					const FValue& Y = Values[B.V[Col]];
					Compared += 1 + FMath::Min(X.Text.Len(), Y.Text.Len()) / TextChars;
					return Builtin::Compare(X, Y) < 0;
				});
			}
			Spend(Compared); // each comparison of the sort, two texts' a pass (the walk below stops if this was past the budget)
		}
		const TArray<FTuple>* Tuples = Entry->Buckets.Find(Key);
		// The first tuple at or past Lo, and the first past Hi (both inclusive: the comparisons themselves run after).
		const auto Bisect = [&](const FValue& Bound, bool bPast)
		{
			int32 L = 0, R = Tuples->Num();
			while (L < R && Spend(1))
			{
				const int32 M = (L + R) / 2;
				const int32 C = Builtin::Compare(Values[(*Tuples)[M].V[Range.Col]], Bound);
				(bPast ? C <= 0 : C < 0) ? L = M + 1 : R = M;
			}
			return L;
		};
		const int32 A = !Tuples || !Range.bLo ? 0 : Bisect(Range.Lo, false);
		const int32 B = !Tuples ? 0 : !Range.bHi ? Tuples->Num() : Bisect(Range.Hi, true);
		if (!Best || B - A < To - From)
		{
			Best = Entry;
			Run = Tuples;
			From = A;
			To = FMath::Max(A, B);
		}
	}
	// Every tuple walked spends a step and is first held to the bounds (a text held to them, a pass over it): one outside
	// them never reaches the rest of the join.
	const auto Inside = [&](const FTuple& Tuple)
	{
		for (const FRange& Range : Ranges)
		{
			const FValue& Value = Values[Tuple.V[Range.Col]];
			if (!Spend(Value.Text.Len() / TextChars) || (Range.bLo && Builtin::Compare(Value, Range.Lo) < 0) ||
				(Range.bHi && Builtin::Compare(Value, Range.Hi) > 0))
			{
				return false;
			}
		}
		return true;
	};
	const auto Visit = [&](const FTuple& Tuple, const FRelation* Exclude)
	{
		return Spend(1) && (!Inside(Tuple) || (Exclude && Exclude->Contains(Tuple)) || Fn(Tuple));
	};
	bool bGoOn = true;
	if (Best)
	{
		for (int32 Index = From; Index < To && bGoOn; ++Index)
		{
			bGoOn = Visit((*Run)[Index], Source.Exclude);
		}
	}
	else if (bLarge && Mask == 0)
	{
		for (TSet<FTuple>::TConstIterator It(Source.Base->All); It && bGoOn; ++It)
		{
			bGoOn = Visit(*It, Source.Exclude);
		}
	}
	else if (bLarge || (Bucket && Mask != 0))
	{
		for (int32 Index = 0; Bucket && Index < Bucket->Num() && bGoOn; ++Index)
		{
			bGoOn = Visit((*Bucket)[Index], Source.Exclude);
		}
	}
	else
	{
		bGoOn = Walk(*Source.Base, Source.Exclude, Mask, Key, Full, Fn);
	}
	return bGoOn && (!Source.Include || Walk(*Source.Include, nullptr, Mask, Key, Full, [&](const FTuple& Tuple) { return !Inside(Tuple) || Fn(Tuple); }));
}
} // namespace McpDatalog
