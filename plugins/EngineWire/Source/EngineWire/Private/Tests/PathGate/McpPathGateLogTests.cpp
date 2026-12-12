#include "Domains/Log/McpLogHistory.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Dom/JsonValue.h"
#include "Domains/Log/McpLogReaders.h"
#include "Domains/Log/McpLogWords.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/OutputDeviceRedirector.h"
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
// naming its own asset by its bare name), not Team B's, not one no request logged (a worker thread's, flushed while Team
// A's request runs), and not its own lines that name Team B's asset, by path or by bare name as the engine names a world
// it closes; Team B reads its own; an unrestricted caller reads all eight. The count a `logged` check reads and the
// warnings a reply carries follow the same rule, and so does which live-log subscriber a line is sent to. A bare name is
// Team B's only when no object of that name is Team A's: a word Team A's request supplied, or one naming its own object
// too, tells it nothing; a name holding '-', a sub-object's name are looked up whole. The words a request supplied are kept
// while it is open, however many calls come meanwhile, and read by a step only the server linked to it. The records of
// the whole editor are refused a caller held to paths.
bool FMcpPathGateLogLinesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	// Names of this run's own: a bare name is judged by every object of that name in memory, earlier runs' included.
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString SecretName = TEXT("PM_LogSecret") + Id;
	const FString MineName = TEXT("PM_LogMine") + Id;
	UPhysicalMaterial* SecretMaterial = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, SecretName);
	const FString Secret = FMcpPathGateFixture::PathOf(SecretMaterial);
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
		Async(EAsyncExecution::Thread, [&Tag]() { UE_LOG(LogTemp, Warning, TEXT("%s a worker thread's"), *Tag); }).Wait();
		GLog->FlushThreadedLogs();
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
		Holding(ForA, TEXT("PM_LogSecret")) + Holding(ForA, TEXT("no request's")) + Holding(ForA, TEXT("worker thread's")), 0);
	const TArray<FString> ForB = ReadAs(&Fixture.B, Matched);
	TestEqual(TEXT("Team B reads its own line, which names its own asset"), ForB.Num(), 1);
	TestEqual(TEXT("an unrestricted caller reads all eight"), ReadAs(nullptr, Matched).Num(), 8);

	bool bEvicted = false;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestEqual(TEXT("a `logged` count for Team A counts its own lines"), History.CountSince(Since, Tag, bEvicted), 3);
		TestEqual(TEXT("and the warnings its reply carries are its own"), Holding(History.WarningsSince(Since, 50), Tag), 3);
	}
	TestEqual(TEXT("an unrestricted count counts every line"), History.CountSince(Since, Tag, bEvicted), 8);

	// What a line names by a bare name, for Team A: a name only Team B's content has, whole when it holds '-', and a
	// sub-object's; not a word its request supplied, nor a name its own content has too.
	const FString Hyphened = TEXT("L_PG-Arena") + Id;
	const FString Door = TEXT("PM_PGDoor") + Id;
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, Hyphened);
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, Door);
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, Door);
	const FString Sub = TEXT("PGSub") + Id;
	NewObject<UPhysicalMaterial>(SecretMaterial, *Sub);
	const FString Supplied = TEXT("pathgate-loglines-supplied-") + Id;
	const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("soundPath"), SecretName);
	McpPrequeueGate::RememberRequestPrincipal(Supplied, Fixture.A); // open: the gate holds its caller until its reply
	McpLogWords::Remember(Supplied, Payload);
	const auto NamedForA = [&Fixture](const FString& Line, const FString& RequestId)
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		const McpLogWords::FScope Words(RequestId);
		return McpLogReaders::NamedNow(Line);
	};
	TestTrue(TEXT("a name only Team B's content has is Team B's"), NamedForA(TEXT("closing ") + SecretName, FString()).Contains(Fixture.TeamB));
	TestTrue(TEXT("one holding '-' is looked up whole"), NamedForA(TEXT("loading ") + Hyphened + TEXT(" done"), FString()).Contains(Fixture.TeamB));
	TestTrue(TEXT("a sub-object's name names its package"), NamedForA(TEXT("ticking ") + Sub, FString()).Contains(Fixture.TeamB));
	TestTrue(TEXT("a word Team A's request supplied names nothing"),
		NamedForA(TEXT("Sound asset '") + SecretName + TEXT("' not found."), Supplied).IsEmpty());
	TestTrue(TEXT("nor a name Team A's own content has too"), NamedForA(TEXT("opening ") + Door, FString()).IsEmpty());
	// Every name a call supplies is kept, past the 4,096th too; a call nesting them deeper than may be kept keeps none
	// (and is refused before it runs).
	TArray<TSharedPtr<FJsonValue>> Names;
	for (int32 Index = 0; Index < 5000; ++Index) { Names.Add(MakeShared<FJsonValueString>(FName(*FString::Printf(TEXT("PGWord%d_%s"), Index, *Id)).ToString())); }
	Names.Add(MakeShared<FJsonValueString>(SecretName));
	const TSharedPtr<FJsonObject> Many = MakeShared<FJsonObject>();
	Many->SetArrayField(TEXT("names"), Names);
	const FString Large = TEXT("pathgate-loglines-many-") + Id;
	McpPrequeueGate::RememberRequestPrincipal(Large, Fixture.A);
	TestTrue(TEXT("a call supplying 5,001 names keeps them all"), McpLogWords::Remember(Large, Many));
	TestTrue(TEXT("so its last names nothing"), NamedForA(TEXT("closing ") + SecretName, Large).IsEmpty());
	TSharedPtr<FJsonValue> Deep = MakeShared<FJsonValueString>(SecretName);
	for (int32 Level = 0; Level <= McpLogWords::MaxSuppliedDepth; ++Level) { Deep = MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{Deep}); }
	const TSharedPtr<FJsonObject> Nested = MakeShared<FJsonObject>();
	Nested->SetField(TEXT("deep"), Deep);
	const FString Deeper = TEXT("pathgate-loglines-deep-") + Id;
	TestFalse(TEXT("one nesting a name too deep keeps none"), McpLogWords::Remember(Deeper, Nested));
	TestTrue(TEXT("so its name is judged"), NamedForA(TEXT("closing ") + SecretName, Deeper).Contains(Fixture.TeamB));
	// A request still open keeps its words however many calls come meanwhile, open or ended, as a long latent call's reply
	// reads them when it runs; a step reads them only when the server linked it to that request, not when its id merely
	// reads as one; once the request has ended, or a later request took its id, they are read no more.
	const auto Later = [&Id](int32 Index) { return FString::Printf(TEXT("pathgate-loglines-later-%d-%s"), Index, *Id); };
	McpPrequeueGate::RememberRequestPrincipal(Later(256), Fixture.A);
	for (int32 Index = 0; Index <= 256; ++Index) { McpLogWords::Remember(Later(Index), Payload); }
	const FString Linked = Large + TEXT("#step1");
	const FString Lookalike = Large + TEXT("#step2");
	McpPrequeueGate::RememberStepPrincipal(Linked, Large, Fixture.A);
	McpPrequeueGate::RememberRequestPrincipal(Lookalike, Fixture.A);
	TestTrue(TEXT("past 257 newer calls an open request's words are kept"), NamedForA(TEXT("closing ") + SecretName, Large).IsEmpty());
	TestTrue(TEXT("and so are the newest open call's"), NamedForA(TEXT("closing ") + SecretName, Later(256)).IsEmpty());
	TestTrue(TEXT("a step the server linked to it reads them"), NamedForA(TEXT("closing ") + SecretName, Linked).IsEmpty());
	TestTrue(TEXT("one whose id only reads as its step does not"), NamedForA(TEXT("closing ") + SecretName, Lookalike).Contains(Fixture.TeamB));
	McpPrequeueGate::ForgetRequestPrincipal(Large); // its reply went
	TestTrue(TEXT("once it has ended they are read no more"), NamedForA(TEXT("closing ") + SecretName, Large).Contains(Fixture.TeamB));
	McpPrequeueGate::RememberRequestPrincipal(Large, Fixture.A);
	TestTrue(TEXT("nor by a later request under its id"), NamedForA(TEXT("closing ") + SecretName, Large).Contains(Fixture.TeamB));
	for (const FString& Ended : {Supplied, Large, Later(256), Linked, Lookalike}) { McpPrequeueGate::ForgetRequestPrincipal(Ended); }

	// The live log: a line goes to a subscriber that owns it and may be shown it, or to one not held to paths.
	FMcpCapabilityPrincipal Owner;
	Owner.Identity = TEXT("loopback");
	Owner.Scopes = {EMcpCapabilityScope::Admin};
	Owner.bAuthenticated = true;
	const FString ByA = McpLogReaders::OwnerOf(Fixture.A);
	const FString ByB = McpLogReaders::OwnerOf(Fixture.B);
	TestTrue(TEXT("Team A is sent its own line"), McpLogReaders::Owns(Fixture.A, ByA) && McpLogReaders::MayShow(Fixture.A, Tag));
	TestFalse(TEXT("not Team B's"), McpLogReaders::Owns(Fixture.A, ByB));
	TestFalse(TEXT("nor one no request logged"), McpLogReaders::Owns(Fixture.A, FString()));
	// What a line names was judged against its writer's paths: Team A's identity reaching Team B's folder too finds nothing
	// outside in a line naming Team B's material, so once narrowed to its own folder it owns no line it logged before.
	FMcpCapabilityPrincipal Wide = Fixture.A;
	Wide.AllowedPathPrefixes.Add(Fixture.TeamB);
	const FString WideLine = TEXT("closing ") + SecretName;
	FString WideNamed;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Wide);
		WideNamed = McpLogReaders::NamedNow(WideLine);
	}
	TestTrue(TEXT("a profile reaching Team B's folder too names nothing outside it there"), WideNamed.IsEmpty());
	TestFalse(TEXT("so narrowed to Team A's folder it is not sent that line"),
		McpLogReaders::MayRead(Fixture.A, McpLogReaders::OwnerOf(Wide), WideLine, WideNamed));
	TestFalse(TEXT("nor its own naming Team B's asset"), McpLogReaders::MayShow(Fixture.A, TEXT("loading ") + Secret));
	const FString Bare = TEXT("closing ") + SecretName;
	TestFalse(TEXT("nor its own naming it by its bare name"), McpLogReaders::MayShow(Fixture.A, Bare, NamedForA(Bare, FString())));
	TestTrue(TEXT("but its own asset by its bare name"), McpLogReaders::MayShow(Fixture.A, MineName, NamedForA(MineName, FString())));
	TestFalse(TEXT("nor a line whose bare names could not be looked up"),
		McpLogReaders::MayShow(Fixture.A, Tag, McpLogReaders::NamesUnread));
	TestTrue(TEXT("Team B is shown its own asset"), McpLogReaders::MayShow(Fixture.B, TEXT("loading ") + Secret));
	TestTrue(TEXT("the owner, held to no path, is sent every line"), McpLogReaders::Owns(Owner, ByB)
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
