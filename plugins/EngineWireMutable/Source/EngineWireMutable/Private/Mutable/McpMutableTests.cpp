// Copyright (c) 2025 EngineWire Contributors

#include "Mutable/McpMutable.h"
#include "Mutable/McpMutableCompileLog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMutableTest, "EngineWire.Character.Mutable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
TMap<FString, int32> MuCounts(const TSharedPtr<FJsonObject>& Verified, const TCHAR* Field)
{
	TMap<FString, int32> Out;
	for (const TSharedPtr<FJsonValue>& Row : Verified->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
	}
	return Out;
}

McpMutable::FOutcome MuOutcome(TArray<int32> Picks, const TCHAR* Result, int32 Triangles, const TCHAR* Look)
{
	McpMutable::FOutcome Out;
	Out.Picks = MoveTemp(Picks);
	Out.Result = Result;
	Out.Triangles = Triangles;
	Out.Look = Look;
	return Out;
}
} // namespace

bool FMcpMutableTest::RunTest(const FString& Parameters)
{
	// Three choices of 3, 2 and 2 options: 1 default + 4 single options, then the 16 option pairs need a few more.
	const TArray<McpMutable::FChoice> Choices = {{TEXT("Hair"), {TEXT("Short"), TEXT("Long"), TEXT("Bald")}}, {TEXT("Hat"), {TEXT("false"), TEXT("true")}, 0, true},
		{TEXT("Look"), {TEXT("Red"), TEXT("Blue")}, 1}};
	int32 Pairs = 0, Covered = 0;
	const TArray<TArray<int32>> Plan = McpMutable::PlanSweep(Choices, 100, Pairs, Covered);
	TestEqual(TEXT("the default first"), Plan[0], TArray<int32>({0, 0, 1}));
	TestEqual(TEXT("option pairs counted"), Pairs, 3 * 2 + 3 * 2 + 2 * 2);
	TestEqual(TEXT("every pair covered"), Covered, Pairs);
	TestTrue(TEXT("each option alone"), Plan.Contains(TArray<int32>({2, 0, 1})) && Plan.Contains(TArray<int32>({0, 1, 1})) && Plan.Contains(TArray<int32>({0, 0, 0})));
	int32 CappedPairs = 0, CappedCovered = 0;
	TestEqual(TEXT("the cap holds"), McpMutable::PlanSweep(Choices, 3, CappedPairs, CappedCovered).Num(), 3);
	TestTrue(TEXT("pairs left over under the cap"), CappedCovered < CappedPairs);

	const TArray<McpMutable::FOutcome> Outcomes = {MuOutcome({0, 0, 1}, TEXT("Success"), 900, TEXT("a")), MuOutcome({1, 0, 1}, TEXT("Success"), 1400, TEXT("b")),
		MuOutcome({2, 0, 1}, TEXT("Error"), 0, TEXT("")), MuOutcome({0, 1, 1}, TEXT("Success"), 900, TEXT("a")), MuOutcome({0, 0, 0}, TEXT("Success"), 0, TEXT("c"))};
	McpMutable::FBudget Budget;
	Budget.MaxTriangles = 1000;
	const TSharedPtr<FJsonObject> Verdict = McpMutable::Judge(Choices, Outcomes, Budget, {}, {}, {TEXT("SkinTone")}, Pairs, Covered);
	const TMap<FString, int32> Problems = MuCounts(Verdict, TEXT("problems"));
	TestEqual(TEXT("generation_failed"), Problems.FindRef(TEXT("generation_failed")), 1);
	TestEqual(TEXT("empty_mesh"), Problems.FindRef(TEXT("empty_mesh")), 1);
	TestEqual(TEXT("dead_option: the hat changes nothing"), Problems.FindRef(TEXT("dead_option")), 1);
	TestEqual(TEXT("over_budget"), Problems.FindRef(TEXT("over_budget")), 1);
	TestEqual(TEXT("unswept"), MuCounts(Verdict, TEXT("notes")).FindRef(TEXT("unswept")), 1);
	TestEqual(TEXT("compile_failed"), MuCounts(McpMutable::Judge(Choices, {}, Budget, {TEXT("bad")}, {}, {}, 0, 0), TEXT("problems")).FindRef(TEXT("compile_failed")), 1);

	// No problem in what was generated is not ok while pairs were left out.
	const auto Alone = [&](int32 Swept) { return McpMutable::Judge(Choices, {MuOutcome({0, 0, 1}, TEXT("Success"), 900, TEXT("a"))}, Budget, {}, {}, {}, Pairs, Swept)->GetStringField(TEXT("verdict")); };
	TestEqual(TEXT("every pair swept"), Alone(Pairs), FString(TEXT("ok")));
	TestEqual(TEXT("some left out"), Alone(Pairs - 1), FString(TEXT("partial")));

	// The compile log takes the compiler's lines from its worker threads as they come, not on a later flush.
	McpMutable::FMutableCompileLog Log;
	TestTrue(TEXT("the log takes lines on any thread"), Log.CanBeUsedOnAnyThread());
	Async(EAsyncExecution::Thread, [&Log]()
	{
		Log.Serialize(TEXT("Node 'Hair' has no mesh"), ELogVerbosity::Error, FName(TEXT("LogMutable")));
		Log.Serialize(TEXT("Texture too large"), ELogVerbosity::Warning, FName(TEXT("LogMutable")));
		Log.Serialize(TEXT("unrelated"), ELogVerbosity::Error, FName(TEXT("LogTemp")));
	}).Wait();
	TArray<FString> Errors, Warnings;
	Log.Take(Errors, Warnings);
	TestEqual(TEXT("the worker's error"), Errors, TArray<FString>({TEXT("Node 'Hair' has no mesh")}));
	TestEqual(TEXT("and its warning, other categories left out"), Warnings, TArray<FString>({TEXT("Texture too large")}));
	return true;
}
#endif
