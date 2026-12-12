// Copyright (c) 2025 EngineWire Contributors
//
// Aggregates (McpDatalog.h): count, sum, mean, min and max over the solutions of an aggregate's body, memoised by group
// for each view while a stratum is evaluated.

#include "Foundation/Datalog/McpDatalog.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/Datalog/McpDatalogBuiltin.h"

namespace McpDatalog
{
bool FEngine::Aggregate(const FRule& Rule, const FAggregate& Agg, EView View, FBinding& Binding, int32& OutValue)
{
	// An aggregate reads only lower strata, which hold still while a stratum is evaluated: each group is folded once.
	// Each look-up hashes the group's values (spent; the fold spends its own steps).
	if (!Spend(InsertSteps))
	{
		return false;
	}
	TArray<int32> Group;
	Group.Reserve(Agg.Group.Num());
	for (const int32 Var : Agg.Group)
	{
		Group.Add(Binding[Var]);
	}
	TMap<TArray<int32>, int32>& Memo = AggMemo[View == EView::Before ? 1 : 0].FindOrAdd(&Agg);
	if (const int32* Known = Memo.Find(Group))
	{
		OutValue = *Known;
		return OutValue != INDEX_NONE;
	}
	const bool bValue = Fold(Rule, Agg, View, Binding, OutValue);
	Memo.Add(MoveTemp(Group), bValue ? OutValue : INDEX_NONE);
	return bValue;
}

bool FEngine::Fold(const FRule& Rule, const FAggregate& Agg, EView View, FBinding& Binding, int32& OutValue)
{
	// The body's own variables are unbound here (Plan binds only Group and earlier variables); each solution is one
	// assignment of them.
	int64 Count = 0;
	bool bAny = false, bFloat = false;
	int64 IntSum = 0;
	double RealSum = 0.0;
	FValue Best;
	TArray<int32> Local;
	for (int32 Var = 0; Var < Binding.Num(); ++Var)
	{
		if (Binding[Var] == INDEX_NONE)
		{
			Local.Add(Var);
		}
	}
	bool bFailed = false;
	Step(Rule, Agg.Body, Agg.Plan, 0, INDEX_NONE, nullptr, View, Binding, [&]()
	{
		++Count;
		if (Agg.Code == EOp::Count)
		{
			return true;
		}
		FValue V;
		// A text taken and compared costs its length (spent as comparisons of long texts are, McpDatalogBudget.cpp).
		if (!Eval(Rule, Agg.Target, Binding, V) || (Agg.Code != EOp::Min && Agg.Code != EOp::Max && !V.IsNumeric()) || !Spend(V.Text.Len() / TextChars))
		{
			bFailed = true;
			return false;
		}
		if (Agg.Code == EOp::Sum || Agg.Code == EOp::Mean)
		{
			bFloat |= V.Type == EType::Float;
			IntSum += V.Type == EType::Number ? V.Int : 0;
			RealSum += V.AsReal();
		}
		else if (!bAny || (Agg.Code == EOp::Min ? Builtin::Compare(V, Best) < 0 : Builtin::Compare(V, Best) > 0))
		{
			Best = V;
		}
		bAny = true;
		return true;
	});
	for (const int32 Var : Local)
	{
		Binding[Var] = INDEX_NONE;
	}
	if (bFailed)
	{
		return false;
	}
	FValue Result;
	if (Agg.Code == EOp::Count)
	{
		Result = FValue::Number(Count);
	}
	else if (Agg.Code == EOp::Sum)
	{
		Result = bFloat || Rule.Exprs[Agg.Target].Type == EType::Float ? FValue::Float(RealSum) : FValue::Number(IntSum);
	}
	else if (Agg.Code == EOp::Mean)
	{
		if (Count == 0)
		{
			return false;
		}
		Result = FValue::Float(RealSum / double(Count));
	}
	else
	{
		if (!bAny)
		{
			return false; // min and max of nothing: no value
		}
		Result = Best;
	}
	OutValue = Intern(Result);
	return true;
}
} // namespace McpDatalog
