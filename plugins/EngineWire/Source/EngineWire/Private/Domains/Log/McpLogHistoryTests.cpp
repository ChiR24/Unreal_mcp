// McpLogHistoryTests.cpp — the kept editor log counts a line repeated within its window on that line's first copy.

#include "Domains/Log/McpLogHistory.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournal.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpLogHistoryRepeatTest,
	"EngineWire.Log.RepeatCollapse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpLogHistoryRepeatTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpLogHistory History; // a ring of its own, never added to GLog
	const FName Category(TEXT("LogMcpRepeatProbe"));
	for (int32 Index = 0; Index < 3; ++Index)
	{
		History.Serialize(TEXT("probe line"), ELogVerbosity::Warning, Category);
	}
	History.Serialize(TEXT("other line"), ELogVerbosity::Warning, Category);
	// Another line between them does not split a repeat: the last lines are scanned, not only the newest.
	History.Serialize(TEXT("probe line"), ELogVerbosity::Warning, Category);
	History.Serialize(TEXT("probe line"), ELogVerbosity::Error, Category); // another severity is another line

	int32 Matched = 0;
	const TArray<FString> Lines = History.Read(10, FString(), Category.ToString(), ELogVerbosity::All, Matched);
	TestEqual(TEXT("three rows: the repeated warning, the other line, the error"), Lines.Num(), 3);
	if (Lines.Num() != 3)
	{
		return false;
	}
	TestTrue(TEXT("the warning is kept once with its count"), Lines[0].Contains(TEXT("probe line (4x, last at ")));
	TestFalse(TEXT("a line logged once carries no count"), Lines[1].Contains(TEXT("x, last at")));
	TestTrue(TEXT("the error of the same text is its own row"), Lines[2].Contains(TEXT("Error: probe line")) &&
		!Lines[2].Contains(TEXT("x, last at")));
	TestEqual(TEXT("each row counts once as a match"), Matched, 3);

	// What a reply says of its call's time: the home screen's own question to Google is no part of it.
	const double Since = FMcpLogHistory::Now();
	History.Serialize(TEXT("HTTP request timed out after 3.00 seconds URL=https://www.google.com/generate_204"), ELogVerbosity::Warning, FName(TEXT("LogHttp")));
	History.Serialize(TEXT("HTTP request timed out after 3.00 seconds URL=https://scores.example/top"), ELogVerbosity::Warning, FName(TEXT("LogHttp")));
	const TArray<FString> Http = History.WarningsSince(Since, 5).FilterByPredicate([](const FString& Line) { return Line.StartsWith(TEXT("LogHttp")); });
	TestEqual(TEXT("a timeout of the game's own is told, the editor's is not"), Http.Num(), 1);
	// Nor is what another call logs meanwhile, as the same line of the game's own is: that call tells it itself.
	McpChangeJournal::BeginRequest(TEXT("log-history-test"), TEXT("another call"));
	History.Serialize(TEXT("probe line"), ELogVerbosity::Error, FName(TEXT("LogUtils")));
	McpChangeJournal::EndRequest();
	const auto Told = [&History, Since] { return History.WarningsSince(Since, 5).ContainsByPredicate([](const FString& Line) { return Line == TEXT("LogUtils: probe line"); }); };
	TestFalse(TEXT("a line logged inside another call is that call's"), Told());
	History.Serialize(TEXT("probe line"), ELogVerbosity::Error, FName(TEXT("LogUtils")));
	TestTrue(TEXT("the game's own of the same text is told once"), Told());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
