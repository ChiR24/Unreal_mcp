// McpPathGateScriptErrorsTests.cpp — the Blueprint runtime errors a caller held to paths is told of, after content their
// text names has gone from memory, when another level floods a code location the caller hit once, and by what its own
// hits said. Team A is held to its folder, Team B to its own, the owner to none.

#include "Domains/Log/McpScriptErrors.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/Log/McpLogHistory.h"
#include "Domains/Log/McpLogReaders.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateScriptErrorsTest, "EngineWire.PathGate.ScriptErrors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateScriptErrors // named: a unity blob merges files, and anonymous helper names collide
{
// The warning lines since Since that Reader (null: the owner) is told, one per line.
TArray<FString> LinesFor(const FMcpScriptErrors& Store, const FMcpCapabilityPrincipal* Reader, double Since)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Reader);
	TArray<FString> Messages;
	return Store.LinesSince(Since, Messages);
}

// runtime_report's list as Reader is told it.
TArray<TSharedPtr<FJsonValue>> ReportFor(const FMcpScriptErrors& Store, const FMcpCapabilityPrincipal* Reader)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Reader);
	return Store.ToJson();
}

// Everything Reader is told of the store, warning lines and report, as one text.
FString ToldTo(const FMcpScriptErrors& Store, const FMcpCapabilityPrincipal* Reader, double Since)
{
	FString Report;
	FJsonSerializer::Serialize(ReportFor(Store, Reader), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Report));
	return FString::Join(LinesFor(Store, Reader, Since), TEXT("\n")) + TEXT("\n") + Report;
}

// The one line of Lines that holds Node, or "".
FString LineAt(const TArray<FString>& Lines, const FString& Node)
{
	const FString* Line = Lines.FindByPredicate([&Node](const FString& Each) { return Each.Contains(Node); });
	return Line ? *Line : FString();
}

// runtime_report's entry for the error at Node, or null when it is not listed.
TSharedPtr<FJsonObject> EntryAt(const TArray<TSharedPtr<FJsonValue>>& Report, const FString& Node)
{
	for (const TSharedPtr<FJsonValue>& Each : Report)
	{
		FString Named;
		if (Each->AsObject()->TryGetStringField(TEXT("node"), Named) && Named == Node)
		{
			return Each->AsObject();
		}
	}
	return nullptr;
}

// The count runtime_report gives the error at Node, or -1 when it is not listed.
int32 CountAt(const TArray<TSharedPtr<FJsonValue>>& Report, const FString& Node)
{
	const TSharedPtr<FJsonObject> Entry = EntryAt(Report, Node);
	return Entry.IsValid() ? static_cast<int32>(Entry->GetNumberField(TEXT("count"))) : -1;
}
} // namespace McpPathGateScriptErrors

// An error's message and its cause are judged by what their bare names named when it was recorded. Team A's Blueprint,
// first raised by Team A's object, read a reference to Team B's material: its cause names the material, and another of
// its errors names it in the message. The material then goes from memory under that name, as a destroyed actor does at
// the next garbage collection, and Team A is told neither name; the owner is told both, and Team A is still told an
// error whose cause names a material of its own that went the same way. And a level's own hit at a code location is not
// pushed out by another level's thousand there: Team A is told of the error with its one hit, and Team B, whose oldest
// hits were dropped, of its count as at least the hits kept, in plain words. Each team's hits are judged by what they said
// themselves: Team A is told a shared error whose first hit, Team B's, named Team B's material, with what its own hit
// said; a hit whose names could not be looked up (a save running) leaves them to its level's next hit, and once looked up
// they are not read again; and of the variables its own hit read, the one whose value names Team B's material by its
// bare name is left out.
bool FMcpPathGateScriptErrorsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateScriptErrors;
	FMcpPathGateFixture Fixture;
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString LevelA = Fixture.TeamA / TEXT("L_PG"), LevelB = Fixture.TeamB / TEXT("L_PG");
	// A material of each team's in a package of that team's, in memory only and kept out of the asset registry.
	const auto Loaded = [&Fixture](const FString& Folder, const FString& Name) -> UObject*
	{
		UPackage* Package = McpCreatePackageOrNull(Folder / Name);
		Fixture.Packages.Add(Package);
		return NewObject<UPhysicalMaterial>(Package, *Name);
	};
	const FString TheirsName = TEXT("PM_PGGoneB") + Id, MineName = TEXT("PM_PGGoneA") + Id;
	UObject* const Gone[] = {Loaded(Fixture.TeamB, TheirsName), Loaded(Fixture.TeamA, MineName)};

	FMcpScriptErrors Store;
	// A new error of Blueprint at Node, as the store keeps one.
	const auto AddError = [&Store](const FString& Blueprint, const FString& Node) -> FMcpScriptErrors::FError&
	{
		FMcpScriptErrors::FError& Error = Store.Errors.AddDefaulted_GetRef();
		Error.BlueprintPath = Blueprint;
		Error.Graph = TEXT("EventGraph");
		Error.Node = Node;
		Error.NodeId = FGuid::NewGuid().ToString();
		return Error;
	};
	const double Since = FMcpLogHistory::Now();
	const TCHAR* const Message = TEXT("Accessed None trying to read property Target");
	// The cause of the first names Team B's material, the message of the second, and the cause of the third Team A's own.
	const FString Nodes[] = {TEXT("Read Theirs"), TEXT("Hit Theirs"), TEXT("Read Mine")};
	const FString Texts[] = {Message, TEXT("Hit ") + TheirsName, Message};
	const FString Named[] = {TheirsName, FString(), MineName};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FMcpScriptErrors::FError& Error = AddError(Fixture.TeamA / TEXT("BP_PGGone") + Id, Nodes[Index]);
		TSharedPtr<FJsonObject> Cause;
		if (!Named[Index].IsEmpty())
		{
			Cause = MakeShared<FJsonObject>();
			Cause->SetStringField(TEXT("kind"), TEXT("destroyed"));
			Cause->SetStringField(TEXT("detail"), FString::Printf(TEXT("Target still points at %s, which was destroyed."), *Named[Index]));
		}
		// As the store reads what the hit said when an error is first raised, looking up its bare names then.
		const FString& Text = Texts[Index];
		FMcpScriptErrors::AddHit(Error, LevelA, TEXT("BP_PGGone_C_0"), 1.0, [&Text, &Cause]() { return FMcpScriptErrors::MakeSaid(Text, nullptr, Cause); });
	}

	// Each goes from memory under its name: a look-up at the reading, as the store made one, finds nothing to judge.
	for (UObject* Each : Gone)
	{
		if (!TestTrue(TEXT("each material is renamed away"), Each->Rename(*(Each->GetName() + TEXT("_Collected")), nullptr,
				REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty)))
		{
			return false;
		}
		Each->MarkAsGarbage();
	}
	TestEqual(TEXT("neither name is found in memory now"), McpLogReaders::NamedEach(TheirsName + TEXT(" ") + MineName).Num(), 0);

	const FString ToA = ToldTo(Store, &Fixture.A, Since);
	TestFalse(TEXT("Team A is told no name of Team B's material that went, in a cause or a message"), ToA.Contains(TheirsName));
	TestTrue(TEXT("but is told its error whose cause names its own material that went, with that cause"),
		ToA.Contains(TEXT("Read Mine")) && ToA.Contains(MineName));
	const FString ToOwner = ToldTo(Store, nullptr, Since);
	TestTrue(TEXT("the owner is told both errors that name Team B's material, and the one naming Team A's"),
		ToOwner.Contains(TEXT("Read Theirs")) && ToOwner.Contains(TEXT("Hit Theirs")) && ToOwner.Contains(TheirsName) && ToOwner.Contains(MineName));

	// An engine Blueprint each team's level runs: Team A's object hits it once, then Team B's past what one error keeps.
	const FString Flood = TEXT("Flood Check");
	{
		FMcpScriptErrors::FError& Error = AddError(TEXT("/Engine/McpPathGate/BP_PGFlood") + Id, Flood);
		const auto Plain = [Message]() { return FMcpScriptErrors::MakeSaid(Message, nullptr, nullptr); };
		FMcpScriptErrors::AddHit(Error, LevelA, TEXT("BP_PGFlood_A"), 1.0, Plain);
		for (int32 Hit = 0; Hit < FMcpScriptErrors::MaxHitsKept + 100; ++Hit)
		{
			FMcpScriptErrors::AddHit(Error, LevelB, TEXT("BP_PGFlood_B"), 2.0, Plain);
		}
	}
	const FString FloodA = LineAt(LinesFor(Store, &Fixture.A, Since), Flood);
	TestTrue(TEXT("Team A is still told of its error in the window, with its one hit, on its own object"),
		FloodA.StartsWith(TEXT("Blueprint runtime error: ")) && FloodA.Contains(TEXT("BP_PGFlood_A")) && !FloodA.Contains(TEXT("BP_PGFlood_B")));
	TestEqual(TEXT("runtime_report counts Team A its one hit"), CountAt(ReportFor(Store, &Fixture.A), Flood), 1);
	const FString FloodB = LineAt(LinesFor(Store, &Fixture.B, Since), Flood);
	TestTrue(TEXT("Team B is told its window's count as at least the hits kept, in plain words, on its own object"),
		FloodB.StartsWith(TEXT("Blueprint runtime error (at least ")) && FloodB.Contains(TEXT("were not kept")) &&
		FloodB.Contains(TEXT("BP_PGFlood_B")) && !FloodB.Contains(TEXT("BP_PGFlood_A")));
	TestEqual(TEXT("runtime_report counts Team B every hit"), CountAt(ReportFor(Store, &Fixture.B), Flood), FMcpScriptErrors::MaxHitsKept + 100);

	// An engine Blueprint first raised by Team B's object, whose text names Team B's material (still in memory), then by
	// Team A's, whose text names nothing of another's.
	const FString SeenName = TEXT("PM_PGSeenB") + Id;
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, SeenName);
	const FString Shared = TEXT("Shared Hit"), Theirs = TEXT("Hit ") + SeenName;
	{
		FMcpScriptErrors::FError& Error = AddError(TEXT("/Engine/McpPathGate/BP_PGSaid") + Id, Shared);
		FMcpScriptErrors::AddHit(Error, LevelB, TEXT("BP_PGSaid_B"), 1.0, [&Theirs]() { return FMcpScriptErrors::MakeSaid(Theirs, nullptr, nullptr); });
		FMcpScriptErrors::AddHit(Error, LevelA, TEXT("BP_PGSaid_A"), 2.0, [Message]() { return FMcpScriptErrors::MakeSaid(Message, nullptr, nullptr); });
	}
	const FString SharedA = LineAt(LinesFor(Store, &Fixture.A, Since), Shared);
	TestTrue(TEXT("Team A is told a shared error Team B's first hit named Team B's material in, with its own hit's text"),
		SharedA.Contains(Message) && SharedA.Contains(TEXT("BP_PGSaid_A")) && !SharedA.Contains(SeenName) && !SharedA.Contains(TEXT("BP_PGSaid_B")));
	TestTrue(TEXT("and Team B with its own"), LineAt(LinesFor(Store, &Fixture.B, Since), Shared).Contains(Theirs));
	const TSharedPtr<FJsonObject> SharedReport = EntryAt(ReportFor(Store, &Fixture.A), Shared);
	TestTrue(TEXT("runtime_report gives Team A its own hit's message"), SharedReport.IsValid() && SharedReport->GetStringField(TEXT("message")) == Message);

	// Team A's own Blueprint, whose first hit came while its names could not be looked up; its next hit's are, and a third
	// hit's are not read again. That hit's object read a variable naming Team B's material by its bare name, and a number.
	const FString Unread = TEXT("Unread Check");
	bool bReadAgain = false;
	{
		FMcpScriptErrors::FError& Error = AddError(Fixture.TeamA / TEXT("BP_PGUnread") + Id, Unread);
		FMcpScriptErrors::AddHit(Error, LevelA, TEXT("BP_PGUnread_C_0"), 1.0, [Message]()
		{
			FMcpScriptErrors::FSaid Saving;
			Saving.Message = Message;
			Saving.TextNamed.Add(McpLogReaders::NamesUnread);
			return Saving;
		});
		TestTrue(TEXT("Team A is told nothing of a hit whose names could not be looked up"), LineAt(LinesFor(Store, &Fixture.A, Since), Unread).IsEmpty());
		TSharedPtr<FJsonObject> Values = MakeShared<FJsonObject>();
		Values->SetStringField(TEXT("Target"), SeenName);
		Values->SetNumberField(TEXT("Health"), 100.0);
		FMcpScriptErrors::AddHit(Error, LevelA, TEXT("BP_PGUnread_C_0"), 2.0, [Message, &Values]() { return FMcpScriptErrors::MakeSaid(Message, Values, nullptr); });
		FMcpScriptErrors::AddHit(Error, LevelA, TEXT("BP_PGUnread_C_0"), 3.0, [Message, &bReadAgain]()
		{
			bReadAgain = true;
			return FMcpScriptErrors::MakeSaid(Message, nullptr, nullptr);
		});
	}
	TestTrue(TEXT("its level's next hit, whose names were looked up, tells Team A of it, all three hits counted"),
		LineAt(LinesFor(Store, &Fixture.A, Since), Unread).StartsWith(TEXT("Blueprint runtime error (3x): ")));
	TestFalse(TEXT("and what a level's hit said is not read again once its names were looked up"), bReadAgain);
	const TSharedPtr<FJsonObject> UnreadA = EntryAt(ReportFor(Store, &Fixture.A), Unread);
	const TSharedPtr<FJsonObject>* ValuesA = nullptr;
	TestTrue(TEXT("runtime_report gives Team A the variable naming nothing outside its paths"), UnreadA.IsValid() &&
		UnreadA->TryGetObjectField(TEXT("values"), ValuesA) && (*ValuesA)->HasField(TEXT("Health")));
	TestFalse(TEXT("not the one naming Team B's material by its bare name"), ToldTo(Store, &Fixture.A, Since).Contains(SeenName));
	const TSharedPtr<FJsonObject> UnreadOwner = EntryAt(ReportFor(Store, nullptr), Unread);
	const TSharedPtr<FJsonObject>* ValuesOwner = nullptr;
	TestTrue(TEXT("the owner is given both"), UnreadOwner.IsValid() && UnreadOwner->TryGetObjectField(TEXT("values"), ValuesOwner) &&
		(*ValuesOwner)->HasField(TEXT("Health")) && (*ValuesOwner)->HasField(TEXT("Target")));
	return true;
}
#endif
