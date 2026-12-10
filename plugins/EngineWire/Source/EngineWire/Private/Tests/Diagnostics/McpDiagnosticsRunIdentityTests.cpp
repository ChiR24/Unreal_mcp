// The diagnostics record names the editor run that wrote it (instanceId, pid, startTimeUtc), on disk and in the
// summaries ue://health shows, so the previous record says which run it was and a reader tells a restart apart.

#include "Tests/Diagnostics/McpDiagnosticsTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
TSharedPtr<FJsonObject> McpTestInstanceInFile(const FString& Path)
{
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(McpTestReadFile(Path));
	return FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid() ? Root->GetObjectField(TEXT("instance")) : nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpDiagnosticsRunIdentityTest,
	"EngineWire.Foundation.Diagnostics.RunIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDiagnosticsRunIdentityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpDiagnosticsTestStore Fixture(5000.0);
	FMcpDiagnosticsSnapshot& Store = Fixture.Store;
	const FString CurrentPath = Fixture.Root + TEXT("/current-session.json");
	const FString PreviousPath = Fixture.Root + TEXT("/previous-session.json");

	// A run starts: the fresh record names it.
	Store.RotateOnStartup();
	const TSharedPtr<FJsonObject> Started = McpTestInstanceInFile(CurrentPath);
	const FString RunId = Started.IsValid() ? Started->GetStringField(TEXT("instanceId")) : FString();
	TestEqual(TEXT("the fresh record's instanceId is a 32-character digest"), RunId.Len(), 32);
	TestEqual(TEXT("the fresh record's pid is this process"), Started.IsValid() ? Started->GetIntegerField(TEXT("pid")) : 0,
		static_cast<int32>(FPlatformProcess::GetCurrentProcessId()));
	TestFalse(TEXT("the fresh record says when the run started"),
		!Started.IsValid() || Started->GetStringField(TEXT("startTimeUtc")).IsEmpty());
	const TSharedPtr<FJsonObject> Shown = Store.CurrentSummaryJson()->GetObjectField(TEXT("instance"));
	TestEqual(TEXT("the summary ue://health shows names the same run"),
		Shown.IsValid() ? Shown->GetStringField(TEXT("instanceId")) : FString(), RunId);

	// The run handles a request: its record keeps the same name.
	Store.RecordAdmission(TEXT("req-run-1"), TEXT("corr-run-1"), TEXT("inspect.get_editor_state"), TEXT("NativeHTTP"), 0);
	Store.RecordTerminal(TEXT("req-run-1"), TEXT("success"));
	TestTrue(TEXT("the run's record is written"), Store.PersistCurrent());
	const TSharedPtr<FJsonObject> Later = McpTestInstanceInFile(CurrentPath);
	TestEqual(TEXT("a run keeps one name"), Later.IsValid() ? Later->GetStringField(TEXT("instanceId")) : FString(), RunId);

	// The editor stops and starts again: a new run with a new name, and the previous record names the old one.
	Store.Reset();
	Store.SetRootOverride(Fixture.Root);
	Fixture.Now += 60.0;
	Store.SetClock([&Fixture]() { return Fixture.Now; });
	Store.RotateOnStartup();
	const TSharedPtr<FJsonObject> Previous = McpTestInstanceInFile(PreviousPath);
	TestEqual(TEXT("the previous record names the run that wrote it"),
		Previous.IsValid() ? Previous->GetStringField(TEXT("instanceId")) : FString(), RunId);
	const TSharedPtr<FJsonObject> ShownPrevious = Store.PreviousSummaryJson()->GetObjectField(TEXT("instance"));
	TestEqual(TEXT("ue://health's previousSession names the old run"),
		ShownPrevious.IsValid() ? ShownPrevious->GetStringField(TEXT("instanceId")) : FString(), RunId);
	const TSharedPtr<FJsonObject> Restarted = McpTestInstanceInFile(CurrentPath);
	const FString NewRunId = Restarted.IsValid() ? Restarted->GetStringField(TEXT("instanceId")) : FString();
	TestEqual(TEXT("the new run is named"), NewRunId.Len(), 32);
	TestNotEqual(TEXT("the new run's name differs from the old one's"), NewRunId, RunId);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
