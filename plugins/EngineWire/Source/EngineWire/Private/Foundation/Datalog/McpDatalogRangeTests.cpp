// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Datalog/McpDatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDatalogRangeTest, "EngineWire.Foundation.DatalogRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpDatalogRangeTest
{
// Each join twice: once with its bounds as comparisons of a lone variable (range scans), once written so no comparison
// is of a lone variable (plain scans). Bounds on float and number columns, both ends, a bound from an expression, one
// read from a lower stratum's derived relation, and a recursive rule reading a range of a relation below it.
const TCHAR* const Program = TEXT(R"DL(
.decl p(j: number, x: float, y: number)
.decl q(i: number, lo: float, hi: float)
.decl hit(i: number, j: number)
.decl hit_plain(i: number, j: number)
hit(i, j) :- q(i, lo, hi), p(j, x, y), x >= lo, x < hi, y > i.
hit_plain(i, j) :- q(i, lo, hi), p(j, x, y), x - lo >= 0.0, hi - x > 0.0, y - i > 0.
.decl wide(j: number, x: float)
wide(j, x) :- p(j, x, _).
.decl near(i: number, j: number)
.decl near_plain(i: number, j: number)
near(i, j) :- q(i, lo, _), wide(j, x), x <= lo + 2.5, x > lo - 2.5.
near_plain(i, j) :- q(i, lo, _), wide(j, x), lo + 2.5 - x >= 0.0, x - (lo - 2.5) > 0.0.
.decl step(i: number, x: float)
.decl step_plain(i: number, x: float)
step(i, lo) :- q(i, lo, _).
step(i, x) :- step(i, s), wide(_, x), x > s, x < s + 1.5.
step_plain(i, lo) :- q(i, lo, _).
step_plain(i, x) :- step_plain(i, s), wide(_, x), x - s > 0.0, s + 1.5 - x > 0.0.
.output hit, hit_plain, near, near_plain, step, step_plain
)DL");

TSet<FString> RowsOf(const McpDatalog::FEngine& Engine, const TCHAR* Name)
{
	TSet<FString> Out;
	for (const TArray<McpDatalog::FValue>& Row : Engine.Rows(Name))
	{
		TArray<FString> Args;
		for (const McpDatalog::FValue& V : Row) Args.Add(V.ToString());
		Out.Add(FString::Join(Args, TEXT(",")));
	}
	return Out;
}
} // namespace McpDatalogRangeTest

bool FMcpDatalogRangeTest::RunTest(const FString&)
{
	using namespace McpDatalog;
	using namespace McpDatalogRangeTest;
	FEngine Engine;
	const FString Error = Engine.LoadSouffle(Program);
	if (!TestTrue(FString::Printf(TEXT("the program loads (%s)"), *Error), Error.IsEmpty()))
	{
		return false;
	}
	FRandomStream R(23);
	// Values on a coarse grid, so bounds land exactly on values (the ends of each range are tested both ways).
	const auto P = [&R](int32 J) { return FFact{TEXT("p"), {FValue::Number(J), FValue::Float(R.RandRange(0, 80) * 0.5), FValue::Number(R.RandRange(0, 30))}}; };
	const auto Q = [&R](int32 I) { const double Lo = R.RandRange(0, 70) * 0.5; return FFact{TEXT("q"), {FValue::Number(I), FValue::Float(Lo), FValue::Float(Lo + R.RandRange(0, 16) * 0.5)}}; };
	TMap<int32, FFact> Ps, Qs;
	FFactSet Start;
	for (int32 J = 0; J < 120; ++J) { Ps.Add(J, P(J)); Start.Add(Ps[J].Name, Ps[J].Args); }
	for (int32 I = 0; I < 25; ++I) { Qs.Add(I, Q(I)); Start.Add(Qs[I].Name, Qs[I].Args); }
	FString ResetError;
	TestTrue(TEXT("the facts load"), Engine.Reset(Start, ResetError));
	static const TCHAR* const Pairs[][2] = {{TEXT("hit"), TEXT("hit_plain")}, {TEXT("near"), TEXT("near_plain")}, {TEXT("step"), TEXT("step_plain")}};
	int32 Differ = 0, Rows = 0;
	for (int32 Round = 0; Round <= 150; ++Round)
	{
		if (Round > 0)
		{
			// A batch moving some facts: each removed as it was and added back changed, so the relations' orders go stale.
			TArray<FFact> Add, Remove;
			TSet<int32> MovedP, MovedQ;
			for (int32 Op = R.RandRange(1, 6); Op > 0; --Op)
			{
				const bool bP = R.FRand() < 0.7f;
				const int32 Key = bP ? R.RandRange(0, 119) : R.RandRange(0, 24);
				bool bSeen = false;
				(bP ? MovedP : MovedQ).Add(Key, &bSeen);
				if (bSeen) continue;
				TMap<int32, FFact>& Into = bP ? Ps : Qs;
				Remove.Add(Into[Key]);
				Into[Key] = bP ? P(Key) : Q(Key);
				Add.Add(Into[Key]);
			}
			Engine.Apply(Add, Remove);
		}
		for (const auto& Pair : Pairs)
		{
			const TSet<FString> Ranged = RowsOf(Engine, Pair[0]), Plain = RowsOf(Engine, Pair[1]);
			Rows += Ranged.Num();
			if ((Ranged.Num() != Plain.Num() || Ranged.Difference(Plain).Num() > 0) && ++Differ <= 3)
			{
				AddError(FString::Printf(TEXT("round %d, %s: %d rows ranged, %d plain"), Round, Pair[0], Ranged.Num(), Plain.Num()));
			}
		}
	}
	AddInfo(FString::Printf(TEXT("151 states, %d rows, %d differ"), Rows, Differ));
	TestEqual(TEXT("every range-scanned join derives what the plain join derives"), Differ, 0);
	TestTrue(TEXT("the joins derive something"), Rows > 1000);
	return true;
}
#endif
