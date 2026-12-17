// McpPathGateScriptErrorsTests.cpp — the Blueprint runtime errors a caller held to paths is told of, after content their
// text names has gone from memory, and when another level floods a code location the caller hit once. Team A is held to
// its folder, Team B to its own, the owner to none.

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

// The count runtime_report gives the error at Node, or -1 when it is not listed.
int32 CountAt(const TArray<TSharedPtr<FJsonValue>>& Report, const FString& Node)
{
	for (const TSharedPtr<FJsonValue>& Each : Report)
	{
		FString Named;
		if (Each->AsObject()->TryGetStringField(TEXT("node"), Named) && Named == Node)
		{
			return static_cast<int32>(Each->AsObject()->GetNumberField(TEXT("count")));
		}
	}
	return -1;
}
} // namespace McpPathGateScriptErrors

// An error's message and its cause are judged by what their bare names named when it was recorded. Team A's Blueprint,
// first raised by Team A's object, read a reference to Team B's material: its cause names the material, and another of
// its errors names it in the message. The material then goes from memory under that name, as a destroyed actor does at
// the next garbage collection, and Team A is told neither name; the owner is told both, and Team A is still told an
// error whose cause names a material of its own that went the same way. And a level's own hit at a code location is not
// pushed out by another level's thousand there: Team A is told of the error with its one hit, and Team B, whose oldest
// hits were dropped, of its count as at least the hits kept, in plain words.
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
	const double Since = FMcpLogHistory::Now();
	const TCHAR* const Message = TEXT("Accessed None trying to read property Target");
	// The cause of the first names Team B's material, the message of the second, and the cause of the third Team A's own.
	const FString Nodes[] = {TEXT("Read Theirs"), TEXT("Hit Theirs"), TEXT("Read Mine")};
	const FString Texts[] = {Message, TEXT("Hit ") + TheirsName, Message};
	const FString Named[] = {TheirsName, FString(), MineName};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FMcpScriptErrors::FError& Error = Store.Errors.AddDefaulted_GetRef();
		Error.Message = Texts[Index];
		Error.BlueprintPath = Fixture.TeamA / TEXT("BP_PGGone") + Id;
		Error.Graph = TEXT("EventGraph");
		Error.Node = Nodes[Index];
		Error.NodeId = FGuid::NewGuid().ToString();
		if (!Named[Index].IsEmpty())
		{
			Error.Cause = MakeShared<FJsonObject>();
			Error.Cause->SetStringField(TEXT("kind"), TEXT("destroyed"));
			Error.Cause->SetStringField(TEXT("detail"), FString::Printf(TEXT("Target still points at %s, which was destroyed."), *Named[Index]));
		}
		FMcpScriptErrors::KeepNames(Error); // as the store looks them up when an error is first raised
		FMcpScriptErrors::AddHit(Error, LevelA, TEXT("BP_PGGone_C_0"), 1.0);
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
		FMcpScriptErrors::FError& Error = Store.Errors.AddDefaulted_GetRef();
		Error.Message = Message;
		Error.BlueprintPath = TEXT("/Engine/McpPathGate/BP_PGFlood") + Id;
		Error.Graph = TEXT("EventGraph");
		Error.Node = Flood;
		Error.NodeId = FGuid::NewGuid().ToString();
		FMcpScriptErrors::KeepNames(Error);
		FMcpScriptErrors::AddHit(Error, LevelA, TEXT("BP_PGFlood_A"), 1.0);
		for (int32 Hit = 0; Hit < FMcpScriptErrors::MaxHitsKept + 100; ++Hit)
		{
			FMcpScriptErrors::AddHit(Error, LevelB, TEXT("BP_PGFlood_B"), 2.0);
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
	return true;
}
#endif
