#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BehaviorTree/BehaviorTree.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "Misc/AutomationTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateHeldCountsTest, "EngineWire.PathGate.HeldCounts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateHeldCountsTest
{
// A handler's reply as it leaves the handler, before the funnel confines it: Caller is the request's (null: the owner).
FMcpCapturedResponse Call(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal* Caller, const FString& Id,
	const FString& Tool, const TSharedPtr<FJsonObject>& Payload)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&] { Subsystem.RunHandlerInProcess(Id, Tool, Payload, nullptr); }, false);
}

TSharedPtr<FJsonObject> Ask(const TCHAR* Key, const TCHAR* Action)
{
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(Key, Action);
	return Payload;
}

int32 Number(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	return Object.IsValid() && Object->HasTypedField<EJson::Number>(Field) ? (int32)Object->GetNumberField(Field) : INDEX_NONE;
}

TSharedPtr<FJsonObject> Child(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	const TSharedPtr<FJsonObject>* Found = nullptr;
	return Object.IsValid() && Object->TryGetObjectField(Field, Found) ? *Found : nullptr;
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
} // namespace McpPathGateHeldCountsTest

// The numbers handlers make of what they find, told to Team A. A number names no content the reply funnel can judge, so
// each is held where it is made: find_text neither lists nor counts a hit whose text names Team B's asset, and a report
// with no directory and the AI asset inventory (both read all of /Game) count only Team A's assets. The owner still
// finds and counts both teams'.
bool FMcpPathGateHeldCountsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateHeldCountsTest;
	FMcpPathGateFixture Fixture;

	// The text a handler finds, as Team A may be told of it.
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestTrue(TEXT("Team A's own asset is told"), McpHandlerUtils::HeldText(Fixture.TeamA + TEXT("/ST_Words.ST_Words")));
		TestFalse(TEXT("prose naming Team B's asset is not"), McpHandlerUtils::HeldText(TEXT("plays ") + Fixture.TeamB + TEXT("/PM_Boss.PM_Boss")));
		TestTrue(TEXT("a folder above Team A's prefix is told"), McpHandlerUtils::HeldText(TEXT("/Game")));
		TestTrue(TEXT("as is the engine's own content"), McpHandlerUtils::HeldText(TEXT("/Engine/BasicShapes/Cube.Cube")));
		TestTrue(TEXT("a slash under no mounted root names no content"), McpHandlerUtils::HeldText(TEXT("half is /2, see /NoSuchMount/X")));
		TestFalse(TEXT("a path that climbs out of Team A's folder is not told"), McpHandlerUtils::HeldText(Fixture.TeamA + TEXT("/../TeamB/X")));
		// An actor kept in a file of its own beside a level answers to that level's map, as the reply judge reads it.
		const auto Mirrored = [](const FString& Map) { return TEXT("/Game/__ExternalActors__") + Map.Mid(5) + TEXT("/1/AB/XYZ"); };
		TestTrue(TEXT("an actor's own file beside Team A's level is told"), McpHandlerUtils::HeldText(Mirrored(Fixture.TeamA + TEXT("/Maps/L_A"))));
		TestFalse(TEXT("one beside Team B's level is not"), McpHandlerUtils::HeldText(Mirrored(Fixture.TeamB + TEXT("/Maps/L_B"))));
	}
	TestTrue(TEXT("the owner is told every path"), McpHandlerUtils::HeldText(Fixture.TeamB + TEXT("/PM_Boss.PM_Boss")));

	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the EngineWire subsystem"), Subsystem))
	{
		return false;
	}
	UStringTable* Words = Fixture.Make<UStringTable>(Fixture.TeamA, TEXT("ST_Words"));
	const auto SetLine = [Words](const TCHAR* Key, const FString& Source)
	{
#if MCP_HAS_STRING_TABLE_DEV_NOTES
		Words->GetMutableStringTable()->SetSourceString(Key, Source, FString());
#else
		Words->GetMutableStringTable()->SetSourceString(Key, Source);
#endif
	};
	SetLine(TEXT("intro"), TEXT("The BossOnly door"));
	SetLine(TEXT("link"), Fixture.TeamB + TEXT("/PM_BossOnly.PM_BossOnly"));
	Fixture.Make<UBehaviorTree>(Fixture.TeamA, TEXT("BT_Own"));
	Fixture.Make<UBehaviorTree>(Fixture.TeamB, TEXT("BT_Boss"));
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_BossOnly"));

	// find_text with no packagePaths reads /Game: Team A's string table holds a line of its own and one naming Team B's
	// asset; the second is neither listed nor counted, so matchCount, truncated and the message say one.
	TSharedPtr<FJsonObject> Find = Ask(TEXT("action"), TEXT("find_text"));
	Find->SetStringField(TEXT("searchText"), TEXT("BossOnly"));
	const FMcpCapturedResponse Found = Call(*Subsystem, &Fixture.A, TEXT("held-counts-find-a"), TEXT("manage_asset"), Find);
	TestTrue(TEXT("Team A's find_text answers"), Found.bSuccess);
	TestEqual(TEXT("its matchCount counts its own line only"), Number(Found.Result, TEXT("matchCount")), 1);
	TestTrue(TEXT("as its message does"), Found.Message.StartsWith(TEXT("1 match(es)")));
	TestFalse(TEXT("and it names nothing of Team B's"), Write(Found.Result).Contains(Fixture.TeamB));
	const TArray<TSharedPtr<FJsonValue>> Root = {MakeShared<FJsonValueString>(Fixture.Root)};
	Find->SetArrayField(TEXT("packagePaths"), Root);
	const FMcpCapturedResponse OwnerFound = Call(*Subsystem, nullptr, TEXT("held-counts-find-owner"), TEXT("manage_asset"), Find);
	TestEqual(TEXT("the owner's find_text counts both lines"), Number(OwnerFound.Result, TEXT("matchCount")), 2);

	// generate_report with no directory reads /Game: its rows, assetCount and scanned are Team A's two assets.
	const TSharedPtr<FJsonObject> Report = Ask(TEXT("action"), TEXT("generate_report"));
	const FMcpCapturedResponse Reported = Call(*Subsystem, &Fixture.A, TEXT("held-counts-report-a"), TEXT("manage_asset"), Report);
	TestEqual(TEXT("Team A's report scans its own assets only"), Number(Reported.Result, TEXT("scanned")), 2);
	TestEqual(TEXT("and lists them only"), Number(Reported.Result, TEXT("assetCount")), 2);
	TestFalse(TEXT("naming nothing of Team B's"), Write(Reported.Result).Contains(Fixture.TeamB));
	Report->SetStringField(TEXT("directory"), Fixture.Root);
	const FMcpCapturedResponse OwnerReported = Call(*Subsystem, nullptr, TEXT("held-counts-report-owner"), TEXT("manage_asset"), Report);
	TestEqual(TEXT("the owner's report of the fixture scans both teams' assets"), Number(OwnerReported.Result, TEXT("scanned")), 4);

	// get_ai_info with no target answers with an inventory of the AI assets under /Game.
	const TSharedPtr<FJsonObject> Info = Ask(TEXT("subAction"), TEXT("get_ai_info"));
	const FMcpCapturedResponse Inventory = Call(*Subsystem, &Fixture.A, TEXT("held-counts-ai-a"), TEXT("manage_ai"), Info);
	const TSharedPtr<FJsonObject> Assets = Child(Inventory.Result, TEXT("assets"));
	TestEqual(TEXT("Team A's inventory counts its own Behavior Tree only"), Number(Child(Assets, TEXT("counts")), TEXT("behaviorTrees")), 1);
	TestEqual(TEXT("as its total does"), Number(Assets, TEXT("total")), 1);
	TestFalse(TEXT("and it names nothing of Team B's"), Write(Inventory.Result).Contains(Fixture.TeamB));
	const FMcpCapturedResponse OwnerInventory = Call(*Subsystem, nullptr, TEXT("held-counts-ai-owner"), TEXT("manage_ai"), Info);
	TestTrue(TEXT("the owner's inventory counts both teams' Behavior Trees"),
		Number(Child(Child(OwnerInventory.Result, TEXT("assets")), TEXT("counts")), TEXT("behaviorTrees")) >= 2);
	return true;
}
#endif
