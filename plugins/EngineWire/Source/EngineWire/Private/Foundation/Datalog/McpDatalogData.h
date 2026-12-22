// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Hash/CityHash.h"

// The data a Datalog program is made of (McpDatalog.h): interned tuples, indexed relations, typed values, and rules as
// the engine evaluates them.
namespace McpDatalog
{
/** The most columns a relation has. */
constexpr int32 MaxArity = 12;
using FMask = uint16;

/** A ground tuple of interned values. */
struct FTuple
{
	int32 V[MaxArity] = {};
	uint8 N = 0;
	bool operator==(const FTuple& Other) const
	{
		if (N != Other.N)
		{
			return false;
		}
		for (int32 Col = 0; Col < N; ++Col)
		{
			if (V[Col] != Other.V[Col])
			{
				return false;
			}
		}
		return true;
	}
	friend uint32 GetTypeHash(const FTuple& Tuple)
	{
		uint32 Hash = ::GetTypeHash(Tuple.N);
		for (int32 Col = 0; Col < Tuple.N; ++Col)
		{
			Hash = HashCombine(Hash, ::GetTypeHash(Tuple.V[Col]));
		}
		return Hash;
	}
};

/** A relation's tuples, with an index for each set of columns a rule looks it up by. */
struct FRelation
{
	TSet<FTuple> All;
	using FBucket = TArray<FTuple, TInlineAllocator<1>>;
	TMap<FMask, TMap<FTuple, FBucket>> Index; // columns (a bit each) -> the tuple's values in them -> tuples
	bool Contains(const FTuple& Tuple) const { return All.Contains(Tuple); }
	bool Add(const FTuple& Tuple);
	/** Takes Tuple out of the set and of each index; OutScanned (when given) adds the bucket entries walked to find it. */
	bool Remove(const FTuple& Tuple, int64* OutScanned = nullptr);
	/** The tuples whose masked columns hold Key's values (Key's other columns zero); null when none. The index for Mask is
	 *  built from every tuple the first time it is asked for, then kept up to date by Add and Remove. */
	const FBucket* Lookup(FMask Mask, const FTuple& Key);
	void Reset() { All.Reset(); Index.Reset(); Sorted.Map.Reset(); ++Version; }
	int32 Num() const { return All.Num(); }
	/** Key's masked columns, the others zero. */
	static FTuple KeyOf(const FTuple& Tuple, FMask Mask);

	/** The tuples of each bucket of equal masked columns sorted by one more column, for scans of a range of it (a join
	 *  bounded by comparisons); built the second time a scan asks for it since the relation last changed (Version):
	 *  a scan made once is cheaper walking the bucket than sorting it. */
	struct FSorted
	{
		uint64 Version = MAX_uint64;
		bool bBuilt = false;
		TMap<FTuple, TArray<FTuple>> Buckets;
	};
	/** The sorted orders by (mask, column). Shared while a scan walks one, and never copied with the relation: a copy
	 *  builds its own. */
	struct FSortedCache
	{
		TMap<uint32, TSharedPtr<FSorted>> Map;
		FSortedCache() = default;
		FSortedCache(const FSortedCache&) {}
		FSortedCache& operator=(const FSortedCache&) { Map.Reset(); return *this; }
		FSortedCache(FSortedCache&&) = default;
		FSortedCache& operator=(FSortedCache&&) = default;
	};
	FSortedCache Sorted;
	uint64 Version = 0; // counts every change
};

enum class EType : uint8
{
	Symbol,
	Number, // 64-bit signed
	Float   // double
};

/** A value: a symbol (compared case for case), a number or a float. */
struct ENGINEWIRE_API FValue
{
	EType Type = EType::Symbol;
	int64 Int = 0;
	double Real = 0.0;
	FString Text;

	static FValue Symbol(const FString& InText) { FValue V; V.Text = InText; return V; }
	static FValue Number(int64 In) { FValue V; V.Type = EType::Number; V.Int = In; return V; }
	static FValue Float(double In) { FValue V; V.Type = EType::Float; V.Real = In == 0.0 ? 0.0 : In; return V; }
	static FValue Bool(bool b) { return Number(b ? 1 : 0); }

	bool IsNumeric() const { return Type != EType::Symbol; }
	double AsReal() const { return Type == EType::Float ? Real : double(Int); }
	/** As clingo would show it: a symbol's text, a number's digits, a float's shortest round-trip form. */
	FString ToString() const;
	bool operator==(const FValue& Other) const
	{
		return Type == Other.Type && (Type == EType::Symbol ? Text.Equals(Other.Text, ESearchCase::CaseSensitive)
			: Type == EType::Number ? Int == Other.Int : Real == Other.Real);
	}
	friend uint32 GetTypeHash(const FValue& Value)
	{
		const uint32 Kind = ::GetTypeHash(uint8(Value.Type));
		if (Value.Type == EType::Symbol)
		{
			// The text's bytes hashed eight at a time (FCrc::StrCrc32 looks a table up four times for each character, tens
			// of times slower), so interning a text costs about what copying it does (McpDatalogBudget.cpp TextChars).
			const uint32 Bytes = uint32(Value.Text.Len() * sizeof(TCHAR));
			return HashCombine(Kind, ::GetTypeHash(CityHash64(reinterpret_cast<const char*>(*Value.Text), Bytes)));
		}
		return HashCombine(Kind, Value.Type == EType::Number ? ::GetTypeHash(Value.Int) : ::GetTypeHash(Value.Real));
	}
};

/** An operator, resolved from its text once when the program is prepared, so evaluation dispatches on a code. */
enum class EOp : uint8
{
	None,
	Add, Sub, Mul, Div, Mod, Pow, BAnd, BOr, BXor, LAnd, LOr,                       // binary
	Cat, Strlen, Substr, Lower, Upper, Ord, ToString, ToNumber, ToFloat, Min, Max, Functor, // calls
	Eq, Ne, Lt, Le, Gt, Ge, Contains, NotContains, Match, NotMatch,                 // comparisons
	Count, Sum, Mean                                                                 // aggregates (and Min, Max)
};

/** An expression in a Soufflé rule (an argument computed from bound variables). */
struct FExpr
{
	enum class EKind : uint8 { Var, Const, Negate, Binary, Call };
	EKind Kind = EKind::Const;
	int32 Id = 0;          // Var: the variable; Const: the value
	FString Op;            // Binary: + - * / % ^ band bor bxor land lor; Call: cat strlen substr ... or @name
	EOp Code = EOp::None;  // Op resolved
	TArray<int32> Args;    // into FRule::Exprs
	EType Type = EType::Symbol; // the type the checker inferred
};

struct FTerm
{
	enum class EKind : uint8 { Var, Const, Any, Expr };
	EKind Kind = EKind::Any;
	int32 Id = 0; // a variable's number within its rule, a value, or (Expr) an index into FRule::Exprs
};

struct FLiteral
{
	enum class EKind : uint8
	{
		Atom,      // Rel(Args), or with bNegated its negation
		Compare,   // Exprs[Left] Op Exprs[Right]; Op is = != < <= > >= contains match. An = with one side a lone
		           // variable not yet bound binds it.
		Aggregate  // Aggregates[Agg]
	};
	EKind Kind = EKind::Atom;
	int32 Rel = INDEX_NONE;
	bool bNegated = false;
	TArray<FTerm, TInlineAllocator<4>> Args;
	FString Op;
	EOp Code = EOp::None; // Op resolved
	int32 Left = INDEX_NONE;
	int32 Right = INDEX_NONE;
	int32 Agg = INDEX_NONE;
};

/** Result = Op Target : { Body }, its body's variables shared with the rest of the rule (Group) bound first. */
struct FAggregate
{
	FString Op; // count sum min max mean
	EOp Code = EOp::None;
	int32 Result = INDEX_NONE; // the variable it binds (or compares, when bound already)
	int32 Target = INDEX_NONE; // into FRule::Exprs; none for count
	TArray<FLiteral> Body;     // atoms, negations and comparisons
	TArray<int32> Group;       // variables of the body that also appear outside it
	TArray<int32> Plan;        // the body's evaluation order with Group bound
};

/** The value bound to each variable of a rule (INDEX_NONE: unbound). */
using FBinding = TArray<int32, TInlineAllocator<24>>;

struct FRule
{
	FLiteral Head;
	TArray<FLiteral> Body;
	TArray<FExpr> Exprs;
	TArray<FAggregate> Aggregates;
	int32 Vars = 0;
	int32 Stratum = 0;
	int32 Line = 0;
	TArray<TArray<int32>> DeltaPlans; // the body's order with nothing bound, first with no delta, then with each literal as the delta
	/** Var > Other (bLower) or Var < Other, from a comparison of the body (each with = too): a bound an atom that binds
	 *  Var can scan its relation within. */
	struct FRangeHint
	{
		int32 Var = INDEX_NONE;
		int32 Other = INDEX_NONE; // into Exprs
		bool bLower = false;
	};
	TArray<FRangeHint> Ranges;
};
} // namespace McpDatalog
