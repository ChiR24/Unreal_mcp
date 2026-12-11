#include "Domains/Log/McpLogHistory.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/Log/McpLogReaders.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateLogLinesTest, "EngineWire.PathGate.LogLines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
int32 Holding(const TArray<FString>& Lines, const FString& Text)
{
	return Lines.FilterByPredicate([&Text](const FString& Line) { return Line.Contains(Text); }).Num();
}
} // namespace

// The editor log as each caller reads it: a line belongs to the caller whose request logged it. Team A reads its own
// lines (one logged through the engine's log, which hands the history the line on the thread that logged it, and one
// naming its own asset by its bare name), not Team B's, not one no request logged, and not its own lines that name Team
// B's asset, by path or by bare name as the engine names a world it closes; Team B reads its own; an unrestricted caller
// reads all seven. The count a `logged` check reads and the warnings a reply carries follow the same rule, and so
// does which live-log subscriber a line is sent to. The records of the whole editor are refused a caller held to paths.
bool FMcpPathGateLogLinesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	// Names of this run's own: a bare name is judged by every object of that name in memory, earlier runs' included.
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString SecretName = TEXT("PM_LogSecret") + Id;
	const FString MineName = TEXT("PM_LogMine") + Id;
	const FString Secret = FMcpPathGateFixture::PathOf(Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, SecretName));
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, MineName);
	const FString Tag = TEXT("McpLogLines") + Id;
	FMcpLogHistory& History = FMcpLogHistory::Get();
	const double Since = FMcpLogHistory::Now();
	const auto Log = [&History](const FMcpCapabilityPrincipal* Caller, const FString& Text)
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
		History.Serialize(*Text, ELogVerbosity::Warning, FName(TEXT("LogMcpPathGate")));
	};
	Log(&Fixture.A, Tag + TEXT(" A's own"));
	Log(&Fixture.B, Tag + TEXT(" B's own, loading ") + Secret);
	Log(nullptr, Tag + TEXT(" no request's"));
	Log(&Fixture.A, Tag + TEXT(" A's, naming ") + Secret);
	Log(&Fixture.A, Tag + TEXT(" A's, closing ") + SecretName + TEXT(", bare"));
	Log(&Fixture.A, Tag + TEXT(" A's, saving ") + MineName + TEXT(", bare"));
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		UE_LOG(LogTemp, Warning, TEXT("%s A's through the log"), *Tag);
	}

	const auto ReadAs = [&History, &Tag](const FMcpCapabilityPrincipal* Reader, int32& OutMatched)
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(Reader);
		return History.Read(100, Tag, FString(), ELogVerbosity::VeryVerbose, OutMatched);
	};
	int32 Matched = 0;
	const TArray<FString> ForA = ReadAs(&Fixture.A, Matched);
	TestEqual(TEXT("Team A reads its own three lines"), ForA.Num(), 3);
	TestEqual(TEXT("and counts no other match"), Matched, 3);
	TestEqual(TEXT("one logged by its request"), Holding(ForA, TEXT("A's own")), 1);
	TestEqual(TEXT("one that came through the engine's log"), Holding(ForA, TEXT("A's through the log")), 1);
	TestEqual(TEXT("one naming its own asset by its bare name"), Holding(ForA, MineName), 1);
	TestEqual(TEXT("not Team B's, nor no request's, nor its own naming Team B's asset by path or bare name"),
		Holding(ForA, TEXT("PM_LogSecret")) + Holding(ForA, TEXT("no request's")), 0);
	const TArray<FString> ForB = ReadAs(&Fixture.B, Matched);
	TestEqual(TEXT("Team B reads its own line, which names its own asset"), ForB.Num(), 1);
	TestEqual(TEXT("an unrestricted caller reads all seven"), ReadAs(nullptr, Matched).Num(), 7);

	bool bEvicted = false;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestEqual(TEXT("a `logged` count for Team A counts its own lines"), History.CountSince(Since, Tag, bEvicted), 3);
		TestEqual(TEXT("and the warnings its reply carries are its own"), Holding(History.WarningsSince(Since, 50), Tag), 3);
	}
	TestEqual(TEXT("an unrestricted count counts every line"), History.CountSince(Since, Tag, bEvicted), 7);

	// The live log: a line goes to a subscriber that owns it and may be shown it, or to one not held to paths.
	const FMcpCapabilityPrincipal Owner;
	const FString ByA = McpCapabilityPrincipal::CallOwner(Fixture.A);
	const FString ByB = McpCapabilityPrincipal::CallOwner(Fixture.B);
	TestTrue(TEXT("Team A is sent its own line"), McpLogReaders::Owns(Fixture.A, ByA) && McpLogReaders::MayShow(Fixture.A, Tag));
	TestFalse(TEXT("not Team B's"), McpLogReaders::Owns(Fixture.A, ByB));
	TestFalse(TEXT("nor one no request logged"), McpLogReaders::Owns(Fixture.A, FString()));
	TestFalse(TEXT("nor its own naming Team B's asset"), McpLogReaders::MayShow(Fixture.A, TEXT("loading ") + Secret));
	const FString Bare = TEXT("closing ") + SecretName;
	TestFalse(TEXT("nor its own naming it by its bare name"),
		McpLogReaders::MayShow(Fixture.A, Bare, McpLogReaders::NamedPackages(Bare)));
	TestTrue(TEXT("but its own asset by its bare name"),
		McpLogReaders::MayShow(Fixture.A, MineName, McpLogReaders::NamedPackages(MineName)));
	TestFalse(TEXT("nor a line whose bare names could not be looked up"),
		McpLogReaders::MayShow(Fixture.A, Tag, McpLogReaders::NamesUnread));
	TestTrue(TEXT("Team B is shown its own asset"), McpLogReaders::MayShow(Fixture.B, TEXT("loading ") + Secret));
	TestTrue(TEXT("an unrestricted subscriber is sent every line"), McpLogReaders::Owns(Owner, ByB)
		&& McpLogReaders::Owns(Owner, FString()) && McpLogReaders::MayShow(Owner, TEXT("loading ") + Secret));

	FString Why;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestTrue(TEXT("a record of the whole editor is refused Team A"),
			McpLogReaders::RefuseWholeEditorRecord(TEXT("UnrealBuildTool's log records"), Why));
		TestTrue(TEXT("and says why"), Why.StartsWith(TEXT("UnrealBuildTool's log records the whole editor")));
	}
	TestFalse(TEXT("and read by an unrestricted caller"), McpLogReaders::RefuseWholeEditorRecord(TEXT("X records"), Why));
	return true;
}
#endif
