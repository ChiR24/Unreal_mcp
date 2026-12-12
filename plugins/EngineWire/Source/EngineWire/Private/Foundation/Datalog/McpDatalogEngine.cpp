// Copyright (c) 2025 EngineWire Contributors
//
// The engine's facts (McpDatalog.h): set from scratch, changed by Apply (Delete and Rederive, stratum by stratum, in
// McpDatalogDRed.cpp), and read back.

#include "Foundation/Datalog/McpDatalog.h"

namespace McpDatalog
{
void FEngine::NoteAdd(int32 Rel, const FTuple& Tuple)
{
	if (Minus[Rel].Contains(Tuple))
	{
		Erase(Minus[Rel], Tuple);
	}
	else
	{
		Insert(Plus[Rel], Tuple);
	}
}

void FEngine::NoteRemove(int32 Rel, const FTuple& Tuple)
{
	if (Plus[Rel].Contains(Tuple))
	{
		Erase(Plus[Rel], Tuple);
	}
	else
	{
		Insert(Minus[Rel], Tuple);
	}
}

void FEngine::ResetToStated()
{
	for (FRelation& Rel : Now)
	{
		Rel.Reset();
	}
	for (const TPair<int32, TSet<FTuple>>& Each : Stated)
	{
		for (const FTuple& Tuple : Each.Value)
		{
			Now[Each.Key].Add(Tuple);
		}
	}
}

void FEngine::Reset(const TArray<FAtomText>& Facts)
{
	ResetToStated();
	for (const FAtomText& Fact : Facts)
	{
		int32 Rel = 0;
		FTuple Tuple;
		if (ToTuple(Fact, Rel, Tuple))
		{
			Now[Rel].Add(Tuple);
		}
	}
	BeginBudget();
	for (int32 Stratum = 0; Stratum < Strata.Num(); ++Stratum)
	{
		Evaluate(Stratum);
	}
}

FChanges FEngine::Apply(const TArray<FAtomText>& Add, const TArray<FAtomText>& Remove)
{
	BeginBudget(); // before the input's changes are noted: they spend this Apply's budget, not the last evaluation's
	for (int32 Rel = 0; Rel < Rels.Num(); ++Rel)
	{
		Plus[Rel].Reset();
		Minus[Rel].Reset();
	}
	FChanges Changes;
	for (const FAtomText& Fact : Remove)
	{
		int32 Rel = 0;
		FTuple Tuple;
		if (!ToTuple(Fact, Rel, Tuple))
		{
			continue;
		}
		// A fact the program states is still stated once a caller's copy of it goes.
		const TSet<FTuple>* Kept = Stated.Find(Rel);
		if ((!Kept || !Kept->Contains(Tuple)) && Now[Rel].Remove(Tuple))
		{
			NoteRemove(Rel, Tuple);
		}
	}
	for (const FAtomText& Fact : Add)
	{
		int32 Rel = 0;
		FTuple Tuple;
		if (ToTuple(Fact, Rel, Tuple) && Now[Rel].Add(Tuple))
		{
			NoteAdd(Rel, Tuple);
		}
	}
	return Finish(MoveTemp(Changes));
}

FChanges FEngine::Finish(FChanges Changes)
{
	for (int32 Stratum = 0; Stratum < Strata.Num(); ++Stratum)
	{
		Update(Stratum, Changes);
	}
	for (int32 Rel = 0; Rel < Rels.Num(); ++Rel)
	{
		const bool bDerived = Rels[Rel].Stratum != INDEX_NONE;
		Changes.Derived += bDerived ? Plus[Rel].Num() + Minus[Rel].Num() : 0;
		if (Rels[Rel].bShown || (!bAnyShown && bDerived))
		{
			for (const FTuple& Tuple : Plus[Rel].All)
			{
				Changes.Added.Add(ToText(Rel, Tuple));
			}
			for (const FTuple& Tuple : Minus[Rel].All)
			{
				Changes.Removed.Add(ToText(Rel, Tuple));
			}
		}
	}
	return Changes;
}

bool FEngine::Reset(const FFactSet& Facts, FString& OutError)
{
	// Checked whole first, so a refused set loads nothing.
	TArray<TPair<int32, TArray<FTuple>>> Tuples;
	Tuples.Reserve(Facts.Rows.Num());
	for (const TPair<FString, FFactSet::FRows>& Each : Facts.Rows)
	{
		const int32* Rel = RelByName.Find(Each.Key);
		if (!Rel)
		{
			OutError = FString::Printf(TEXT("%s is not a relation of the program"), *Each.Key);
			return false;
		}
		if (Each.Value.bRagged)
		{
			OutError = FString::Printf(TEXT("%s was given rows of different lengths"), *Each.Key);
			return false;
		}
		TArray<FTuple>& Into = Tuples.Emplace_GetRef(*Rel, TArray<FTuple>()).Value;
		Into.SetNum(Each.Value.Num());
		const int32 Arity = FMath::Max(Each.Value.Arity, 0);
		for (int32 Row = 0; Row < Into.Num(); ++Row)
		{
			if (!ToTuple(*Rel, TArrayView<const FValue>(Each.Value.Values.GetData() + Row * Arity, Arity), Into[Row], &OutError))
			{
				return false;
			}
		}
	}
	ResetToStated();
	for (const TPair<int32, TArray<FTuple>>& Each : Tuples)
	{
		Now[Each.Key].All.Reserve(Now[Each.Key].All.Num() + Each.Value.Num());
		for (const FTuple& Tuple : Each.Value)
		{
			Now[Each.Key].Add(Tuple);
		}
	}
	BeginBudget();
	for (int32 Stratum = 0; Stratum < Strata.Num(); ++Stratum)
	{
		Evaluate(Stratum);
	}
	if (!StopWhy.IsEmpty())
	{
		OutError = StopWhy;
		return false;
	}
	return true;
}

FChanges FEngine::Apply(const TArray<FFact>& Add, const TArray<FFact>& Remove)
{
	BeginBudget();
	for (int32 Rel = 0; Rel < Rels.Num(); ++Rel)
	{
		Plus[Rel].Reset();
		Minus[Rel].Reset();
	}
	FChanges Changes;
	for (const bool bAdd : {false, true})
	{
		for (const FFact& Fact : bAdd ? Add : Remove)
		{
			const int32* Rel = RelByName.Find(Fact.Name);
			FTuple Tuple;
			if (!Rel || !ToTuple(*Rel, Fact.Args, Tuple, nullptr))
			{
				continue;
			}
			if (bAdd ? Now[*Rel].Add(Tuple) : Now[*Rel].Remove(Tuple))
			{
				bAdd ? NoteAdd(*Rel, Tuple) : NoteRemove(*Rel, Tuple);
			}
		}
	}
	return Finish(MoveTemp(Changes));
}

TArray<TArray<FValue>> FEngine::Rows(const FString& Name) const
{
	TArray<TArray<FValue>> Out;
	if (const int32* Rel = RelByName.Find(Name))
	{
		Out.Reserve(Now[*Rel].Num());
		for (const FTuple& Tuple : Now[*Rel].All)
		{
			TArray<FValue>& Row = Out.AddDefaulted_GetRef();
			for (int32 Col = 0; Col < Tuple.N; ++Col)
			{
				Row.Add(Values[Tuple.V[Col]]);
			}
		}
	}
	return Out;
}

bool FEngine::Holds(const FString& Name) const
{
	const int32* Rel = RelByName.Find(Name);
	return Rel && Now[*Rel].Num() > 0;
}

TArray<FAtomText> FEngine::Shown() const
{
	TArray<FAtomText> Out;
	for (int32 Rel = 0; Rel < Rels.Num(); ++Rel)
	{
		if (Rels[Rel].bShown || (!bAnyShown && Rels[Rel].Stratum != INDEX_NONE))
		{
			for (const FTuple& Tuple : Now[Rel].All)
			{
				Out.Add(ToText(Rel, Tuple));
			}
		}
	}
	return Out;
}

TArray<FAtomText> FEngine::Facts(const FString& Name, int32 Arity) const
{
	TArray<FAtomText> Out;
	if (const int32* Rel = RelIds.Find(FString::Printf(TEXT("%s/%d"), *Name, Arity)))
	{
		for (const FTuple& Tuple : Now[*Rel].All)
		{
			Out.Add(ToText(*Rel, Tuple));
		}
	}
	return Out;
}

int32 FEngine::Count(const FString& Name, int32 Arity) const
{
	const int32* Rel = RelIds.Find(FString::Printf(TEXT("%s/%d"), *Name, Arity));
	return Rel ? Now[*Rel].Num() : 0;
}
} // namespace McpDatalog
