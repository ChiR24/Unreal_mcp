// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Foundation/Datalog/McpDatalogData.h"
#include "Foundation/Datalog/Regex/McpDatalogRegex.h"
#include "Core/Compatibility/McpVersionCompatibility.h" // GetTypeHash(TArray) where the engine has none (its join maps)

// A Datalog engine that keeps its answer as its facts change. A program is stratified Datalog in one of two syntaxes:
// clingo's (rules `head :- a, not b.`, variables in capitals, `_` for any value, quoted strings and plain names as
// values, `#show p/n.`), read by Load, or Soufflé's (`.decl` with column types symbol, number and float, `!` negation,
// comparisons, arithmetic, string functors, native `@functors`, and count, sum, min, max and mean aggregates), read by
// LoadSouffle. Either is evaluated bottom-up, one stratum at a time, by semi-naive iteration. Facts added and removed
// afterwards update the derived relations by Delete and Rederive (Gupta, Mumick and Subrahmanian, SIGMOD 1993): every
// derived fact that used a removed fact (or a negated fact that now holds) is taken out, those with another derivation
// are put back, and what the added facts derive is propagated, stratum by stratum, so the work follows the size of the
// change and what it reaches, not the size of the program's facts. An aggregate is stratified like a negation; when
// the facts under it change, only the groups those facts fall in are taken out and derived again. Each Apply reports the
// shown facts that came and went.
namespace McpDatalog
{
/** A ground atom as text: its predicate and its values (strings without their quotes, as clingo shows them). */
struct FAtomText
{
	FString Name;
	TArray<FString> Args;
};

/** A ground atom with typed values (a Soufflé program's facts). */
struct FFact
{
	FString Name;
	TArray<FValue> Args;
};

/** Facts grouped by relation, the fast way to hand a program its input. */
struct ENGINEWIRE_API FFactSet
{
	/** One relation's rows, end to end. */
	struct FRows
	{
		int32 Arity = INDEX_NONE;
		bool bRagged = false; // rows of different lengths were added
		TArray<FValue> Values;
		int32 Num() const { return Arity > 0 ? Values.Num() / Arity : Arity == 0 ? Count : 0; }
		int32 Count = 0;      // rows added (a nullary relation's rows hold no values)
	};
	TMap<FString, FRows> Rows;
	void Add(const FString& Relation, TArrayView<const FValue> Values);
	void Add(const FString& Relation, std::initializer_list<FValue> Values) { Add(Relation, TArrayView<const FValue>(Values.begin(), int32(Values.size()))); }
	/** The same, with no string built: rows added to the relation added to last find it without a lookup. */
	void Add(const TCHAR* Relation, std::initializer_list<FValue> Values) { Add(Relation, TArrayView<const FValue>(Values.begin(), int32(Values.size()))); }
	void Add(const TCHAR* Relation, TArrayView<const FValue> Values);
	int32 Num() const;

	FFactSet() = default;
	FFactSet(const FFactSet& Other) : Rows(Other.Rows) {}
	FFactSet& operator=(const FFactSet& Other) { Rows = Other.Rows; Last = nullptr; return *this; }
	FFactSet(FFactSet&& Other) : Rows(MoveTemp(Other.Rows)) {}
	FFactSet& operator=(FFactSet&& Other) { Rows = MoveTemp(Other.Rows); Last = nullptr; return *this; }

private:
	void AddTo(FRows& Into, TArrayView<const FValue> Values);
	FString LastName; // the relation added to last, and its rows (valid until a relation is added)
	FRows* Last = nullptr;
};

/** The facts an Apply changed among the shown relations. */
struct FChanges
{
	TArray<FAtomText> Added;
	TArray<FAtomText> Removed;
	int32 Derived = 0;      // derived facts that changed, shown or not
	int32 Overdeleted = 0;  // derived facts taken out on the way (DRed's over-estimate)
	int32 Rederived = 0;    // of those, the ones put back
};

/** A native functor (@name in a Soufflé program): a pure function of its arguments. False: no value (the rule does not
 *  fire for these arguments). */
using FFunctor = TFunction<bool(TArrayView<const FValue> Args, FValue& Out)>;

class ENGINEWIRE_API FEngine
{
public:
	/** Reads Program in clingo's syntax (rules and #show lines; facts too, which hold beside every set of facts given and
	 *  which no Apply removes); an error names the line, empty when it parses and stratifies. With bDerive the program's
	 *  own facts are derived at once, under the budget set (SetBudget first; Stopped() says if it ran out); without, by
	 *  the Reset a caller makes next, the only evaluation then (read nothing and Apply nothing before it). */
	FString Load(const FString& Program, bool bDerive = true);

	/** Reads Program in Soufflé's syntax (Souffle/McpSouffleAst.h): its .decl lines give each relation's column types,
	 *  .output marks the shown relations and .functor declares the native functors, each of which must have been given to
	 *  SetFunctor first. Rules are checked for safety and types, and stratified; facts in the program are kept, and
	 *  derived as Load says. */
	FString LoadSouffle(const FString& Program, bool bDerive = true);

	/** The function behind @Name, for LoadSouffle. */
	void SetFunctor(const FString& Name, FFunctor Functor) { Functors.Add(Name, MoveTemp(Functor)); }

	/** The most work one Reset or Apply (or Load's derivation) may do. Past any of it the evaluation stops where it is:
	 *  Stopped() says why, and the relations hold only what was derived so far (Reset again before reading them). A Load
	 *  may do as much again to plan its rules, and refuses the program past it. Every kind of work is spent in steps
	 *  weighed by its rough cost, so a budget of steps bounds the time whatever the rules' shape. The defaults stop only
	 *  a runaway (more facts than memory holds, a text doubled without end): a caller that runs rules it was sent, such
	 *  as query_result's, sets tighter ones, before it loads them. */
	struct FBudget
	{
		int64 Steps = 10000000000ll; // all evaluation work, each kind weighed by its cost (McpDatalogBudget.cpp)
		int64 Derived = 100000000;   // facts the rules derive (each time one is derived)
		int64 Text = 256000000;      // characters of new text its expressions build (cat(x, x) again and again)
	};
	void SetBudget(const FBudget& InBudget) { Budget = InBudget; }
	/** Why the last Reset or Apply stopped before it was done; empty when it finished. */
	const FString& Stopped() const { return StopWhy; }

	/** Sets every input fact at once and derives from scratch (semi-naive). Facts are (name, values) pairs. */
	void Reset(const TArray<FAtomText>& Facts);
	/** The same with typed facts; false with OutError naming the first fact whose relation, arity or column types do not
	 *  match the program's declarations (no fact is then loaded), or saying why the evaluation stopped (Stopped()). */
	bool Reset(const FFactSet& Facts, FString& OutError);

	/** Adds and removes input facts and brings every derived relation up to date (DRed). */
	FChanges Apply(const TArray<FAtomText>& Add, const TArray<FAtomText>& Remove);
	FChanges Apply(const TArray<FFact>& Add, const TArray<FFact>& Remove);

	/** The shown facts now held (every derived relation when the program shows none). */
	TArray<FAtomText> Shown() const;
	/** The facts of one relation. */
	TArray<FAtomText> Facts(const FString& Name, int32 Arity) const;
	int32 Count(const FString& Name, int32 Arity) const;
	/** The typed rows of a relation of a Soufflé program, by name (each relation has one arity there). */
	TArray<TArray<FValue>> Rows(const FString& Name) const;
	/** Whether a relation of a Soufflé program holds any row (a nullary one: whether it holds). */
	bool Holds(const FString& Name) const;

	/** Soufflé's -p: with profiling on, each rule's evaluation time and the tuples it emitted are kept, by rule. */
	struct FRuleProfile
	{
		int32 Line = 0;
		FString Head;
		double Seconds = 0.0;
		int64 Emitted = 0;
	};
	void SetProfiling(bool bOn) { bProfiling = bOn; RuleSeconds.Reset(); RuleEmitted.Reset(); }
	TArray<FRuleProfile> Profile() const;

	int32 RelationCount() const { return Rels.Num(); }
	int32 StratumCount() const { return Strata.Num(); }
	int32 RuleCount() const { return Rules.Num(); }

private:
	struct FRelInfo
	{
		FString Name;
		int32 Arity = 0;
		int32 Stratum = INDEX_NONE; // INDEX_NONE: input facts only
		bool bShown = false;
		TArray<EType> Types; // declared column types (a Soufflé program); empty: untyped, every value a symbol
	};
	/** A view of a relation for one literal of a join: Base without Exclude, with Include (any may be null). */
	struct FSource
	{
		FRelation* Base = nullptr;
		FRelation* Exclude = nullptr;
		FRelation* Include = nullptr;
	};
	enum class EView : uint8 { Now, Before };
	struct FBound
	{
		int32 Var = INDEX_NONE;
		int32 Value = INDEX_NONE;
	};

	void Clear();
	int32 Intern(const FString& Text);
	int32 Intern(const FValue& Value);
	int32 RelOf(const FString& Name, int32 Arity, bool bCreate);
	bool ToTuple(const FAtomText& Atom, int32& OutRel, FTuple& OutTuple);
	bool ToTuple(int32 Rel, TArrayView<const FValue> Values, FTuple& OutTuple, FString* OutError);
	FAtomText ToText(int32 Rel, const FTuple& Tuple) const;
	FString Stratify();
	/** Orders, checks and stores each rule's evaluation (aggregate bodies included); an error names the unsafe rule. */
	FString Prepare();

	/** The order Rule's body is evaluated in: literal At first (INDEX_NONE: none), then, as written, each positive atom,
	 *  each other literal as soon as the variables it needs are bound (Bound holds those bound before). Empty with
	 *  bUnsafe when some literal can never be evaluated. */
	TArray<int32> Plan(const FRule& Rule, const TArray<FLiteral>& Body, int32 At, TBitArray<> Bound, bool& bUnsafe) const;
	/** Plan for a rule of the program, kept for the next join with the same delta literal and bound variables. */
	const TArray<int32>& PlanFor(const FRule& Rule, int32 At, const TBitArray<>& Bound, bool& bUnsafe);

	/** Every head Rule derives with body literal At drawn from Delta (INDEX_NONE: none drawn from a delta), each other
	 *  positive literal and every negated one read in View (Before: as the relations were before this Apply). With
	 *  bDeltaNegated the literal At is negated and matched positively against Delta. Head pre-binds the head; Fixed
	 *  pre-binds variables. */
	void Join(const FRule& Rule, int32 At, FRelation* Delta, EView View, const FTuple* Head, TFunctionRef<bool(const FTuple&)> Emit,
		TArrayView<const FBound> Fixed = TArrayView<const FBound>());
	bool Step(const FRule& Rule, const TArray<FLiteral>& Body, const TArray<int32>& Order, int32 Index, int32 At, FRelation* Delta,
		EView View, FBinding& Binding, TFunctionRef<bool()> Done);
	/** Fn for each tuple of a positive atom's relation in View whose Mask columns hold Key's values (Full: every column);
	 *  false when Fn stopped. Where a comparison of the rule's body bounds a column the atom binds (Var > e, Var < e,
	 *  e's variables bound), only the tuples in that column's range are walked, from the relation's order sorted by it:
	 *  of several bounded columns, the one whose range holds the fewest tuples. The comparisons still run after. */
	bool Scan(const FRule& Rule, const TArray<FLiteral>& Body, const FLiteral& Literal, const FBinding& Binding, FMask Mask, const FTuple& Key,
		FMask Full, EView View, TFunctionRef<bool(const FTuple&)> Fn);
	/** Rule's range hints, from the comparisons of its body. */
	static void RangeHints(FRule& Rule);
	/** Whether an atom (its variables bound in Binding, its `_` columns free) matches a fact of its relation in View. */
	bool Exists(const FLiteral& Literal, const FBinding& Binding, EView View);
	bool Eval(const FRule& Rule, int32 Expr, const FBinding& Binding, FValue& Out) const;
	/** Expr's value: the value table's own entry for a variable or a constant (not copied), else evaluated into Scratch;
	 *  null when it has none. Valid until the next value is interned. */
	const FValue* Ref(const FRule& Rule, int32 Expr, const FBinding& Binding, FValue& Scratch) const;
	/** Agg's value for the group Binding holds (memoized per stratum); false when it has none (a min of nothing). */
	bool Aggregate(const FRule& Rule, const FAggregate& Agg, EView View, FBinding& Binding, int32& OutValue);
	bool Fold(const FRule& Rule, const FAggregate& Agg, EView View, FBinding& Binding, int32& OutValue);
	bool EmitHead(const FRule& Rule, const FBinding& Binding, FTuple& Out);
	FSource SourceOf(int32 Rel, EView View);
	void Evaluate(int32 Stratum);
	void Update(int32 Stratum, FChanges& Changes);
	/** The bindings of Agg's group variables that a change to the relations under it can move. */
	void ChangedGroups(const FRule& Rule, const FAggregate& Agg, TSet<TArray<int32>>& Out);
	void NoteAdd(int32 Rel, const FTuple& Tuple);
	void NoteRemove(int32 Rel, const FTuple& Tuple);
	FChanges Finish(FChanges Changes);

	// The budget (McpDatalogBudget.cpp). Spending is const: expressions are evaluated const and spend text. Each kind of
	// work weighs roughly its time against a tuple walked, a literal tried, an operator applied or a fact derived (1
	// each): JoinSteps a join begun (its bindings set up), RoundSteps a round of semi-naive evaluation (its deltas made
	// and freed), InsertSteps a tuple hashed into (or out of) a set or an index or a value interned, TextChars the
	// characters of text one step reads, copies, compares or hashes, CallSteps a functor called (and one more for each
	// argument it is handed), ConvertSteps a number written as text or read back from it, PlanSteps the variables a
	// literal needs and binds listed.
	// One to a declaration: MSVC refuses the second of a list in a class exported from its module (C2487).
	static constexpr int64 JoinSteps = 8; static constexpr int64 RoundSteps = 32; static constexpr int64 InsertSteps = 8; static constexpr int64 TextChars = 8;
	static constexpr int64 CallSteps = 2; static constexpr int64 ConvertSteps = 48; static constexpr int64 PlanSteps = 4;
	struct FLeft
	{
		int64 Steps = 0;
		int64 Derived = 0;
		int64 Text = 0;
	};
	void BeginBudget();
	/** Spends Steps; false once any budget is spent, and every join then stops. */
	bool Spend(int64 Steps) const;
	/** Fn for each tuple of Rel (not in Exclude) whose Mask columns hold Key's values (Full: every column), a step spent
	 *  on each tuple walked, excluded or not; false when Fn or the budget stopped it. */
	bool Walk(FRelation& Rel, const FRelation* Exclude, FMask Mask, const FTuple& Key, FMask Full, TFunctionRef<bool(const FTuple&)> Fn) const;
	/** Rel's bucket for Key's Mask columns, the index it builds the first time spent (each tuple put in it) before it is
	 *  built: null, with nothing built, when that is past the budget. */
	const FRelation::FBucket* BucketOf(FRelation& Rel, FMask Mask, const FTuple& Key) const;
	/** Rel.Add and Rel.Remove, the hashing they do spent (the set and each index; the bucket walked to remove); once the
	 *  budget is spent they change nothing and answer false, so a stopped evaluation lands nothing more. */
	bool Insert(FRelation& Rel, const FTuple& Tuple) const;
	bool Erase(FRelation& Rel, const FTuple& Tuple) const;
	bool Derive() const;
	bool Stop(const TCHAR* What, int64 Of) const;
	/** A call of a built-in or native functor (E) on Args into Out, its text spent; false when it has no value. */
	bool Call(const FExpr& E, TArrayView<const FValue> Args, FValue& Out) const;
	/** Whether comparison Op holds between A and B (contains and match as themselves, not negated); false when the
	 *  budget ran out on it. */
	bool Test(EOp Op, const FValue& A, const FValue& B, bool& bHolds);
	/** Pattern (a symbol) compiled, kept by its text case for case; null when it does not compile. */
	const Regex::FRegex* RegexFor(const FValue& Pattern);
	/** Refuses a rule of the program whose match takes a constant pattern that does not compile; empty when none. */
	FString CheckPatterns(const FRule& Rule) const;
	FBudget Budget;
	mutable FLeft Left;
	mutable FString StopWhy;
	TMap<FValue, TSharedPtr<const Regex::FRegex>> Regexes; // by FValue, whose == and hash are case for case (FString's are not)

	TArray<FValue> Values;
	TMap<FValue, int32> ValueIds;    // symbols
	TMap<uint64, int32> FloatIds;    // floats by their bits
	TMap<uint64, int32> WideNumberIds; // numbers outside NumberIds' range
	TMap<FString, FFunctor> Functors;
	TArray<FRelInfo> Rels;
	TMap<FString, int32> RelIds; // name/arity
	TMap<FString, int32> RelByName; // a Soufflé program's relations by name
	TArray<FRule> Rules;
	TArray<TArray<int32>> Strata; // the rules of each stratum, in evaluation order
	TArray<FRelation> Now;
	TArray<FRelation> Plus, Minus; // this Apply's net change of each relation so far
	/** The facts a clingo program states for its input relations: held beside every set of facts Reset is given, and
	 *  never removed by Apply. */
	TMap<int32, TSet<FTuple>> Stated;
	/** Every relation empty but for the program's own stated facts. */
	void ResetToStated();
	bool bAnyShown = false;
	TMap<TArray<int32>, TPair<bool, TArray<int32>>> PlanCache; // (rule, delta literal, bound variables) -> (unsafe, order)
	TArray<int32> NumberIds; // the value id of each small non-negative number, INDEX_NONE until interned
	TMap<const FAggregate*, TMap<TArray<int32>, int32>> AggMemo[2]; // per view (Now, Before): group values -> value
	bool bProfiling = false;
	TArray<double> RuleSeconds;
	TArray<int64> RuleEmitted;
	friend struct FSouffleLowering;
};
} // namespace McpDatalog
