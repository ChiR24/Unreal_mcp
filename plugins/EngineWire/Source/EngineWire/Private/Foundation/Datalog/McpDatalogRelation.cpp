// Copyright (c) 2025 EngineWire Contributors
//
// Relations and fact sets (McpDatalog.h): indexed tuple sets, an engine cleared, and its relations by name and arity.

#include "Foundation/Datalog/McpDatalog.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpDatalog
{
FTuple FRelation::KeyOf(const FTuple& Tuple, FMask Mask)
{
	FTuple Key;
	Key.N = Tuple.N;
	for (int32 Col = 0; Col < Tuple.N; ++Col)
	{
		Key.V[Col] = (Mask & (1 << Col)) ? Tuple.V[Col] : 0;
	}
	return Key;
}

void FFactSet::Add(const FString& Relation, TArrayView<const FValue> Values)
{
	const int32 Before = Rows.Num();
	FRows& Into = Rows.FindOrAdd(Relation);
	if (Rows.Num() != Before)
	{
		Last = nullptr; // a new relation may have moved the rows held
	}
	AddTo(Into, Values);
}

void FFactSet::Add(const TCHAR* Relation, TArrayView<const FValue> Values)
{
	// Names compare as the map's keys do, blind to case.
	if (!Last || FCString::Stricmp(Relation, *LastName) != 0)
	{
		Last = &Rows.FindOrAdd(Relation);
		LastName = Relation;
	}
	AddTo(*Last, Values);
}

void FFactSet::AddTo(FRows& Into, TArrayView<const FValue> Values)
{
	if (Into.Arity == INDEX_NONE)
	{
		Into.Arity = Values.Num();
	}
	if (Values.Num() != Into.Arity)
	{
		Into.bRagged = true;
		return;
	}
	Into.Values.Append(Values.GetData(), Values.Num());
	++Into.Count;
}

int32 FFactSet::Num() const
{
	int32 Total = 0;
	for (const TPair<FString, FRows>& Each : Rows)
	{
		Total += Each.Value.Count;
	}
	return Total;
}

bool FRelation::Add(const FTuple& Tuple)
{
	bool bHad = false;
	All.Add(Tuple, &bHad);
	if (bHad)
	{
		return false;
	}
	++Version;
	for (TPair<FMask, TMap<FTuple, FBucket>>& Each : Index)
	{
		Each.Value.FindOrAdd(KeyOf(Tuple, Each.Key)).Add(Tuple);
	}
	return true;
}

bool FRelation::Remove(const FTuple& Tuple)
{
	if (All.Remove(Tuple) == 0)
	{
		return false;
	}
	++Version;
	for (TPair<FMask, TMap<FTuple, FBucket>>& Each : Index)
	{
		const FTuple Key = KeyOf(Tuple, Each.Key);
		if (FBucket* Bucket = Each.Value.Find(Key))
		{
			Bucket->RemoveSingleSwap(Tuple, MCP_DISALLOW_SHRINKING);
			if (Bucket->Num() == 0)
			{
				Each.Value.Remove(Key);
			}
		}
	}
	return true;
}

bool FRelation::ForEach(FMask Mask, const FTuple& Key, FMask Full, const FRelation* Exclude, TFunctionRef<bool(const FTuple&)> Fn)
{
	if (Mask == Full)
	{
		return !Contains(Key) || (Exclude && Exclude->Contains(Key)) || Fn(Key);
	}
	const auto Visit = [Exclude, &Fn](const auto& Tuples)
	{
		for (const FTuple& Tuple : Tuples)
		{
			if ((!Exclude || !Exclude->Contains(Tuple)) && !Fn(Tuple))
			{
				return false;
			}
		}
		return true;
	};
	if (Mask == 0)
	{
		return Visit(All);
	}
	const FBucket* Bucket = Lookup(Mask, Key);
	return !Bucket || Visit(*Bucket);
}

const FRelation::FBucket* FRelation::Lookup(FMask Mask, const FTuple& Key)
{
	TMap<FTuple, FBucket>* Built = Index.Find(Mask);
	if (!Built)
	{
		Built = &Index.Add(Mask);
		for (const FTuple& Tuple : All)
		{
			Built->FindOrAdd(KeyOf(Tuple, Mask)).Add(Tuple);
		}
	}
	return Built->Find(Key);
}

void FEngine::Clear()
{
	Values.Reset();
	ValueIds.Reset();
	FloatIds.Reset();
	WideNumberIds.Reset();
	NumberIds.Reset();
	PlanCache.Reset();
	Rels.Reset();
	RelIds.Reset();
	RelByName.Reset();
	Rules.Reset();
	Strata.Reset();
	Now.Reset();
	Plus.Reset();
	Minus.Reset();
	Stated.Reset();
	bAnyShown = false;
	// Value 0 stands for an unset column in index keys and is never a real value's id.
	Values.Add(FValue::Symbol(TEXT("\x01unset")));
}

int32 FEngine::RelOf(const FString& Name, int32 Arity, bool bCreate)
{
	const FString Key = FString::Printf(TEXT("%s/%d"), *Name, Arity);
	if (const int32* Id = RelIds.Find(Key))
	{
		return *Id;
	}
	if (!bCreate)
	{
		return INDEX_NONE;
	}
	FRelInfo& Info = Rels.AddDefaulted_GetRef();
	Info.Name = Name;
	Info.Arity = Arity;
	Now.AddDefaulted();
	Plus.AddDefaulted();
	Minus.AddDefaulted();
	RelIds.Add(Key, Rels.Num() - 1);
	return Rels.Num() - 1;
}

} // namespace McpDatalog
