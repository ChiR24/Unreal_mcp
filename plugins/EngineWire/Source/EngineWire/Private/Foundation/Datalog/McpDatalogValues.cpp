// Copyright (c) 2025 EngineWire Contributors
//
// Values (McpDatalog.h): their text, their interned ids, and ground atoms as tuples of ids and back.

#include "Foundation/Datalog/McpDatalog.h"

namespace McpDatalog
{
FString FValue::ToString() const
{
	if (Type == EType::Symbol)
	{
		return Text;
	}
	if (Type == EType::Number)
	{
		return FString::Printf(TEXT("%lld"), Int);
	}
	// The shortest form that reads back as the same double.
	for (int32 Digits = 1; Digits <= 17; ++Digits)
	{
		const FString Shortest = FString::Printf(TEXT("%.*g"), Digits, Real);
		if (FCString::Atod(*Shortest) == Real)
		{
			return Shortest;
		}
	}
	return FString::Printf(TEXT("%.17g"), Real);
}

int32 FEngine::Intern(const FValue& Value)
{
	// Small non-negative numbers (states, indexes, counts) are looked up by value, not hashed.
	constexpr int64 Dense = 1 << 20;
	const bool bDense = Value.Type == EType::Number && Value.Int >= 0 && Value.Int < Dense;
	if (bDense && Value.Int < NumberIds.Num() && NumberIds[Value.Int] != INDEX_NONE)
	{
		return NumberIds[Value.Int];
	}
	if (bDense)
	{
		if (Value.Int >= NumberIds.Num())
		{
			NumberIds.Reserve(FMath::Min<int64>(Dense, FMath::Max<int64>(Value.Int + 1, NumberIds.Num() * 2)));
			while (NumberIds.Num() <= Value.Int)
			{
				NumberIds.Add(INDEX_NONE);
			}
		}
		NumberIds[Value.Int] = Values.Add(Value);
		return NumberIds[Value.Int];
	}
	// Other numbers and floats by their bits (a float's zero is always +0), with no text hashed or kept.
	if (Value.Type != EType::Symbol)
	{
		uint64 Bits = 0;
		if (Value.Type == EType::Float)
		{
			FMemory::Memcpy(&Bits, &Value.Real, sizeof(Bits));
		}
		else
		{
			Bits = uint64(Value.Int);
		}
		// Keyed by the bits through MurmurHash3's 64-bit finalizer, a bijection: round floats keep their low bits zero,
		// which the map's own hash of a uint64 would send to a few buckets.
		Bits ^= Bits >> 33;
		Bits *= 0xff51afd7ed558ccdull;
		Bits ^= Bits >> 33;
		Bits *= 0xc4ceb9fe1a85ec53ull;
		Bits ^= Bits >> 33;
		TMap<uint64, int32>& Ids = Value.Type == EType::Float ? FloatIds : WideNumberIds;
		if (const int32* Id = Ids.Find(Bits))
		{
			return *Id;
		}
		const int32 Id = Values.Add(Value);
		Ids.Add(Bits, Id);
		return Id;
	}
	if (const int32* Id = ValueIds.Find(Value))
	{
		return *Id;
	}
	const int32 Id = Values.Add(Value);
	ValueIds.Add(Value, Id);
	return Id;
}

int32 FEngine::Intern(const FString& Text)
{
	return Intern(FValue::Symbol(Text));
}

bool FEngine::ToTuple(const FAtomText& Atom, int32& OutRel, FTuple& OutTuple)
{
	OutRel = RelOf(Atom.Name, Atom.Args.Num(), true);
	// mcp-cap: input (no fact is that wide: text is refused by the parser and the Souffle lowering, and facts built in code have fixed arity under it)
	if (Atom.Args.Num() > MaxArity || Rels[OutRel].Stratum != INDEX_NONE)
	{
		return false; // a derived relation's facts come from its rules
	}
	OutTuple = FTuple();
	OutTuple.N = uint8(Atom.Args.Num());
	for (int32 At = 0; At < Atom.Args.Num(); ++At)
	{
		// A typed relation reads its numbers back from their text, as a program's facts would write them.
		const EType Type = Rels[OutRel].Types.IsValidIndex(At) ? Rels[OutRel].Types[At] : EType::Symbol;
		OutTuple.V[At] = Type == EType::Symbol ? Intern(Atom.Args[At])
			: Intern(Type == EType::Number ? FValue::Number(FCString::Atoi64(*Atom.Args[At])) : FValue::Float(FCString::Atod(*Atom.Args[At])));
	}
	return true;
}

bool FEngine::ToTuple(int32 Rel, TArrayView<const FValue> Args, FTuple& OutTuple, FString* OutError)
{
	const FRelInfo& Info = Rels[Rel];
	if (Args.Num() != Info.Arity || Info.Stratum != INDEX_NONE)
	{
		if (OutError)
		{
			*OutError = Info.Stratum != INDEX_NONE ? FString::Printf(TEXT("%s is derived by rules; it takes no input facts"), *Info.Name)
				: FString::Printf(TEXT("%s has %d columns, given %d"), *Info.Name, Info.Arity, Args.Num());
		}
		return false;
	}
	OutTuple = FTuple();
	OutTuple.N = uint8(Args.Num());
	for (int32 Col = 0; Col < Args.Num(); ++Col)
	{
		const EType Want = Info.Types.IsValidIndex(Col) ? Info.Types[Col] : EType::Symbol;
		if (Args[Col].Type == Want)
		{
			OutTuple.V[Col] = Intern(Args[Col]);
		}
		else if (Want == EType::Float && Args[Col].Type == EType::Number)
		{
			OutTuple.V[Col] = Intern(FValue::Float(double(Args[Col].Int)));
		}
		else
		{
			if (OutError)
			{
				*OutError = FString::Printf(TEXT("%s column %d is a %s, given %s"), *Info.Name, Col + 1,
					Want == EType::Symbol ? TEXT("symbol") : Want == EType::Number ? TEXT("number") : TEXT("float"), *Args[Col].ToString());
			}
			return false;
		}
	}
	return true;
}

FAtomText FEngine::ToText(int32 Rel, const FTuple& Tuple) const
{
	FAtomText Out;
	Out.Name = Rels[Rel].Name;
	for (int32 At = 0; At < Tuple.N; ++At)
	{
		Out.Args.Add(Values[Tuple.V[At]].ToString());
	}
	return Out;
}
} // namespace McpDatalog
