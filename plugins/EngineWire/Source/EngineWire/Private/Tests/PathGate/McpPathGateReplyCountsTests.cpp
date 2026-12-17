#include "Core/Security/McpReplyScope.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/AssetWorkflow/Operations/McpAssetListCursor.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateReplyCountsTest, "EngineWire.PathGate.ReplyCounts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateReplyCountsTest
{
// {A} and {B} written for the two teams' folders.
TSharedPtr<FJsonObject> Json(const FMcpPathGateFixture& Fixture, const FString& Text)
{
	TSharedPtr<FJsonObject> Object;
	const FString Filled = Text.Replace(TEXT("{A}"), *Fixture.TeamA, ESearchCase::CaseSensitive)
		.Replace(TEXT("{B}"), *Fixture.TeamB, ESearchCase::CaseSensitive);
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Filled), Object);
	return Object;
}

FString Write(const TSharedPtr<FJsonObject>& Object)
{
	FString Out;
	if (Object.IsValid())
	{
		FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
	}
	return Out;
}

// A handler's reply as it leaves the handler, before the funnel confines it: Caller is the request's (null: the owner).
FMcpCapturedResponse Call(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal* Caller, const FString& Id,
	const FString& Tool, const TSharedPtr<FJsonObject>& Payload)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&] { Subsystem.RunHandlerInProcess(Id, Tool, Payload, nullptr); }, false);
}

int32 Number(const FMcpCapturedResponse& Reply, const TCHAR* Field)
{
	return Reply.Result.IsValid() && Reply.Result->HasTypedField<EJson::Number>(Field) ? (int32)Reply.Result->GetNumberField(Field) : INDEX_NONE;
}
} // namespace McpPathGateReplyCountsTest

// What the numbers in a reply to Team A say. The judge sets a count beside a list that lost entries to what is left and
// withholds a total past the list, drops a list entry emptied of Team B's content, and its warning counts nothing; a
// count named for a plural in -es (matches, matchCount) and a bare total beside one cut list are judged so too, and a
// count whose name fits two lists (match, matches) is withheld. At the
// source, where a number names no content to judge: an asset listing's totals and folders, a cursor that carries Team
// B's folder, and an audit's facts and its "came and went since the last call" cover only what Team A may see.
bool FMcpPathGateReplyCountsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateReplyCountsTest;
	FMcpPathGateFixture Fixture;

	// The judge alone.
	TSharedPtr<FJsonObject> Result = Json(Fixture, TEXT(R"({
		"allMaps": [{"name": "L_A", "path": "{A}/Maps/L_A"}, {"name": "L_B", "path": "{B}/Maps/L_B"}, {"name": "L_B2", "path": "{B}/Maps/L_B2"}],
		"allMapsCount": 3,
		"findings": {
			"broken": [{"asset": "{A}/M_A", "missing": "{A}/Gone"}, {"asset": "{B}/M_B", "missing": "{B}/Gone"}], "brokenCount": 7,
			"cycles": [["{B}/X", "{B}/Y"], ["{A}/P", "{A}/Q"]], "cyclesCount": 2,
			"unused": ["{A}/U"], "unusedCount": 1
		},
		"page": {"assets": ["{A}/SM_A", "{B}/SM_B"], "folders": ["{A}/Sub"], "folderCount": 1, "count": 2, "totalCount": 120},
		"both": {"actors": ["{A}/X", "{B}/X"], "levels": ["{A}/L", "{B}/L"], "count": 2, "total": 2},
		"same": {"items": ["{A}/I1", "{A}/I2"], "references": ["{A}/R", "{B}/R"], "count": 2, "total": 2},
		"found": {"matches": [{"asset": "{A}/BP_A", "text": "{A}/M_A"}, {"asset": "{A}/BP_A", "text": "{B}/M_B"}], "matchCount": 2},
		"twin": {"match": ["{A}/M1", "{B}/M2"], "matches": ["{A}/X", "{B}/Y"], "matchCount": 2},
		"kin": {"match": ["{A}/M1", "{A}/M2"], "matches": ["{A}/X", "{B}/Y"], "matchCount": 2},
		"sheet": {"assets": [{"assetPath": "{A}/T_A"}, {"assetPath": "{B}/T_B"}], "total": 2},
		"paged": {"assets": ["{A}/T_A", "{B}/T_B"], "total": 40}
	})"));
	FString Message = TEXT("Listed.");
	TestTrue(TEXT("a reply naming Team B's content is confined"), McpReplyScope::Confine(Fixture.A, TEXT("reply-counts-judge"), Message, Result));
	const TSharedPtr<FJsonObject> Findings = Result->GetObjectField(TEXT("findings"));
	TestEqual(TEXT("a list's count is what is left of it"), (int32)Result->GetNumberField(TEXT("allMapsCount")), 1);
	TestFalse(TEXT("a count past the list (cut at a limit) is withheld"), Findings->HasField(TEXT("brokenCount")));
	TestEqual(TEXT("a cycle of Team B's packages goes whole, not as an empty row"), Findings->GetArrayField(TEXT("cycles")).Num(), 1);
	TestEqual(TEXT("and is not counted"), (int32)Findings->GetNumberField(TEXT("cyclesCount")), 1);
	TestEqual(TEXT("a list that lost nothing keeps its count"), (int32)Findings->GetNumberField(TEXT("unusedCount")), 1);
	const TSharedPtr<FJsonObject> Page = Result->GetObjectField(TEXT("page"));
	TestEqual(TEXT("count beside the one list cut is what is left"), (int32)Page->GetNumberField(TEXT("count")), 1);
	TestFalse(TEXT("a total of pages the reply does not hold is withheld"), Page->HasField(TEXT("totalCount")));
	TestEqual(TEXT("another list's count stays"), (int32)Page->GetNumberField(TEXT("folderCount")), 1);
	TestFalse(TEXT("count beside two cut lists may be of either: withheld"), Result->GetObjectField(TEXT("both"))->HasField(TEXT("count")));
	TestFalse(TEXT("so may count beside one cut list and another as long: withheld"), Result->GetObjectField(TEXT("same"))->HasField(TEXT("count")));
	TestEqual(TEXT("matchCount beside matches is what is left"), (int32)Result->GetObjectField(TEXT("found"))->GetNumberField(TEXT("matchCount")), 1);
	TestFalse(TEXT("matchCount beside match and matches, both cut, may be of either: withheld"), Result->GetObjectField(TEXT("twin"))->HasField(TEXT("matchCount")));
	TestFalse(TEXT("as is matchCount beside matches cut and match uncut, which it may count"), Result->GetObjectField(TEXT("kin"))->HasField(TEXT("matchCount")));
	TestEqual(TEXT("total beside the one list cut is what is left"), (int32)Result->GetObjectField(TEXT("sheet"))->GetNumberField(TEXT("total")), 1);
	TestFalse(TEXT("a total past the list is withheld"), Result->GetObjectField(TEXT("paged"))->HasField(TEXT("total")));
	TestFalse(TEXT("total beside two cut lists is withheld"), Result->GetObjectField(TEXT("both"))->HasField(TEXT("total")));
	TestFalse(TEXT("as is total beside a cut list and another as long"), Result->GetObjectField(TEXT("same"))->HasField(TEXT("total")));
	const FString Written = Write(Result);
	TestFalse(TEXT("nothing of Team B's is left"), Written.Contains(Fixture.TeamB));
	const TArray<TSharedPtr<FJsonValue>>* Warnings = nullptr;
	const FString Warning = Result->TryGetArrayField(TEXT("warnings"), Warnings) && Warnings->Num() > 0 ? Warnings->Last()->AsString() : FString();
	TestTrue(TEXT("the reply says it was held"), Warning.Contains(TEXT("held to the paths this caller may use")));
	bool bDigit = false;
	for (const TCHAR Each : Warning)
	{
		bDigit |= FChar::IsDigit(Each);
	}
	TestFalse(TEXT("and does not count what it left out"), bDigit);

	// At the source: an asset listing with no path lists /Game, and a name filter over it was a search of every team's
	// asset and folder names.
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the EngineWire subsystem"), Subsystem))
	{
		return false;
	}
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_BossOnly"));
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamB + TEXT("/BossOnlyFolder"), TEXT("PM_Inside"));
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_BossOnlyA"));
	TSharedPtr<FJsonObject> Search = MakeShared<FJsonObject>();
	Search->SetStringField(TEXT("action"), TEXT("list"));
	Search->SetStringField(TEXT("filter"), TEXT("BossOnly"));
	const FMcpCapturedResponse Owner = Call(*Subsystem, nullptr, TEXT("reply-counts-list-owner"), TEXT("manage_asset"), Search);
	TestTrue(TEXT("the owner's search finds both teams' assets"), Number(Owner, TEXT("totalCount")) >= 2);
	TestTrue(TEXT("and Team B's folder"), Write(Owner.Result).Contains(Fixture.TeamB + TEXT("/BossOnlyFolder")));
	const FMcpCapturedResponse Held = Call(*Subsystem, &Fixture.A, TEXT("reply-counts-list-a"), TEXT("manage_asset"), Search);
	TestTrue(TEXT("Team A's search answers"), Held.bSuccess);
	TestEqual(TEXT("its total counts its own asset only"), Number(Held, TEXT("totalCount")), 1);
	TestEqual(TEXT("as does its page"), Number(Held, TEXT("count")), 1);
	TestEqual(TEXT("and no folder of Team B's"), Number(Held, TEXT("folderCount")), 0);
	TestFalse(TEXT("its reply names nothing of Team B's"), Write(Held.Result).Contains(Fixture.TeamB) || Held.Message.Contains(Fixture.TeamB));

	// A cursor carries the folder it continues, which the gate cannot read: Team B's is refused, Team A's own continues.
	TSharedPtr<FJsonObject> Continued = MakeShared<FJsonObject>();
	Continued->SetStringField(TEXT("action"), TEXT("list"));
	Continued->SetStringField(TEXT("cursor"), McpEncodeAssetListCursor({0, Fixture.TeamB, McpGetAssetListRevision()}));
	const FMcpCapturedResponse Forged = Call(*Subsystem, &Fixture.A, TEXT("reply-counts-cursor-b"), TEXT("manage_asset"), Continued);
	TestEqual(TEXT("a cursor into Team B's folder is refused"), Forged.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	TestFalse(TEXT("naming nothing of Team B's"), Forged.Message.Contains(Fixture.TeamB));
	Continued->SetStringField(TEXT("cursor"), McpEncodeAssetListCursor({0, Fixture.TeamA, McpGetAssetListRevision()}));
	const FMcpCapturedResponse Own = Call(*Subsystem, &Fixture.A, TEXT("reply-counts-cursor-a"), TEXT("manage_asset"), Continued);
	TestEqual(TEXT("one into its own folder continues its listing"), Number(Own, TEXT("totalCount")), 1);

	// An audit with no paths reads /Game: its facts and findings are Team A's own packages, and what came and went since
	// its last call is its own, not Team B's work in between.
	TSharedPtr<FJsonObject> Audit = MakeShared<FJsonObject>();
	Audit->SetStringField(TEXT("action"), TEXT("audit_project"));
	Audit->SetArrayField(TEXT("audits"), TArray<TSharedPtr<FJsonValue>>());
	Audit->SetStringField(TEXT("rules"), TEXT("seen(P) :- asset(P). #show seen/1."));
	const FMcpCapturedResponse First = Call(*Subsystem, &Fixture.A, TEXT("reply-counts-audit-1"), TEXT("manage_asset"), Audit);
	const TSharedPtr<FJsonObject>* Facts = nullptr;
	TestTrue(TEXT("Team A's audit answers"), First.bSuccess && First.Result->TryGetObjectField(TEXT("facts"), Facts));
	TestEqual(TEXT("its facts count its own package only"), Facts ? (int32)(*Facts)->GetNumberField(TEXT("assets")) : INDEX_NONE, 1);
	TestTrue(TEXT("as its message does"), First.Message.StartsWith(TEXT("Audited 1 package(s)")));
	TestFalse(TEXT("and it names nothing of Team B's"), Write(First.Result).Contains(Fixture.TeamB));
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_Later"));
	const FMcpCapturedResponse Second = Call(*Subsystem, &Fixture.A, TEXT("reply-counts-audit-2"), TEXT("manage_asset"), Audit);
	const TSharedPtr<FJsonObject>* Stats = nullptr;
	TestTrue(TEXT("its next audit is incremental"), Second.bSuccess && Second.Result->TryGetObjectField(TEXT("incremental"), Stats));
	TestEqual(TEXT("Team B's new package is not read for it"), Stats ? (int32)(*Stats)->GetNumberField(TEXT("packagesRetaken")) : INDEX_NONE, 0);
	TestEqual(TEXT("nor counted as a fact that came"), Stats ? (int32)(*Stats)->GetNumberField(TEXT("factsCame")) : INDEX_NONE, 0);
	TestTrue(TEXT("nor told in its message"), Second.Message.EndsWith(TEXT("0 finding(s) came and 0 went since the last call.")));

	// The owner's audit of the fixture still reads both teams.
	const TArray<TSharedPtr<FJsonValue>> Root = {MakeShared<FJsonValueString>(Fixture.Root)};
	Audit->SetArrayField(TEXT("paths"), Root);
	const FMcpCapturedResponse Whole = Call(*Subsystem, nullptr, TEXT("reply-counts-audit-owner"), TEXT("manage_asset"), Audit);
	TestTrue(TEXT("the owner's audit counts both teams' packages"), Whole.bSuccess && Whole.Message.StartsWith(TEXT("Audited 4 package(s)")));
	return true;
}
#endif
