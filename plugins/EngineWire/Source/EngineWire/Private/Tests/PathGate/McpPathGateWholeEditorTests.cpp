// McpPathGateWholeEditorTests.cpp — a caller held to content paths is refused, before anything is queued, what acts on
// the whole editor or project: a record whose stance is refused, a folded action or a parameter a confined record still
// refuses, an extension record that changes something and declares no stance or content path, and a console command that
// compiles or loads native code. The same calls from a caller not held to paths, and a confined record's other actions,
// are not refused for that reason. A held caller audits its own SaveGame classes, never every caller's save files, and is
// refused a stats capture by console.

#include "Core/Security/McpPrequeueGate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/Records/McpPrequeueRecordPolicy.h"
#include "Domains/ConsoleCommand/McpConsoleRefusal.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "Misc/AutomationTest.h"
#include "Tests/McpTestFixtures.h"
#include "Tests/PathGate/McpPathGateFixture.h"

namespace McpPathGateWholeEditorTest
{
// As native execute and script steps ask: the capability and the action the server resolved.
FMcpPrequeueRequest Native(const FMcpCapabilityPrincipal& Caller, const TCHAR* Id, const TCHAR* Action,
                           const TSharedPtr<FJsonObject>& Payload)
{
	FMcpPrequeueRequest Request;
	Request.Principal = &Caller;
	Request.CapabilityId = Id;
	Request.ResolvedAction = Action;
	Request.Payload = Payload;
	return Request;
}

// As the bridge asks once it has made payload action and subAction agree: the parent tool and the sub-action.
FMcpPrequeueRequest Bridge(const FMcpCapabilityPrincipal& Caller, const TCHAR* Tool, const TSharedPtr<FJsonObject>& Payload)
{
	FMcpPrequeueRequest Request;
	Request.Principal = &Caller;
	Request.DispatchAction = Tool;
	Request.Payload = Payload;
	return Request;
}

FString Code(const FMcpPrequeueRequest& Request)
{
	const FMcpAuthorizationDecision Decision =
		McpCapabilityAuthorization::CheckHeldCallers(*Request.Principal, McpPrequeueGate::ResolveDemand(Request));
	return Decision.bAllowed ? FString(TEXT("allowed")) : Decision.ErrorCode;
}

FMcpCapabilityRecord Extension(const TCHAR* Stance, const TCHAR* Param)
{
	FMcpCapabilityRecord Record;
	Record.Id = TEXT("extension.held_caller_test");
	Record.Effect = TEXT("write");
	Record.Policy = MakeShared<FJsonObject>();
	Record.Policy->SetStringField(TEXT("requiredScope"), TEXT("write"));
	if (*Stance) Record.Policy->SetStringField(TEXT("heldCallers"), Stance);
	const TSharedPtr<FJsonObject> Properties = MakeShared<FJsonObject>();
	Properties->SetObjectField(Param, MakeShared<FJsonObject>());
	Record.InputSchema = MakeShared<FJsonObject>();
	Record.InputSchema->SetObjectField(TEXT("properties"), Properties);
	return Record;
}

FString ConsoleCode(const FMcpCapabilityPrincipal* Caller, const TCHAR* Command)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	FString Why, OutCode;
	McpConsoleRefusal(Command, Why, OutCode);
	return OutCode;
}

// audit_save_games as Caller runs it (null: the owner), with one check named when Check is not empty.
FMcpCapturedResponse AuditSaves(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal* Caller, const TCHAR* Check,
                                const FString& Id)
{
	const TSharedPtr<FJsonObject> Payload = McpTestFields({ { TEXT("subAction"), TEXT("audit_save_games") } });
	if (*Check)
	{
		TArray<TSharedPtr<FJsonValue>> Checks;
		Checks.Add(MakeShared<FJsonValueString>(Check));
		Payload->SetArrayField(TEXT("checks"), Checks);
	}
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&] { Subsystem.RunHandlerInProcess(Id, TEXT("system_control"), Payload, nullptr); }, false);
}
} // namespace McpPathGateWholeEditorTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateWholeEditorTest, "EngineWire.PathGate.WholeEditor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPathGateWholeEditorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateWholeEditorTest;
	if (!TestTrue(TEXT("capability store is ready"), FMcpCapabilityStore::Get().IsReady()))
	{
		return false;
	}
	const FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Owner = Fixture.A;
	Owner.Identity = TEXT("scoped:owner");
	Owner.AllowedPathPrefixes.Reset();
	const FString Refused = TEXT("PATH_NOT_PERMITTED");
	const FString Allowed = TEXT("allowed");

	// A refused record: project settings are the project's, not the caller's content.
	const TSharedPtr<FJsonObject> Setting = McpTestFields({ { TEXT("section"), TEXT("/Script/EngineSettings.GeneralProjectSettings") },
		{ TEXT("key"), TEXT("ProjectName") }, { TEXT("value"), TEXT("Taken") } });
	TestEqual(TEXT("set_project_setting is refused to a held caller (native)"),
		Code(Native(Fixture.A, TEXT("system_control.set_project_setting"), TEXT("set_project_setting"), Setting)), Refused);
	Setting->SetStringField(TEXT("subAction"), TEXT("set_project_setting"));
	TestEqual(TEXT("set_project_setting is refused to a held caller (bridge)"),
		Code(Bridge(Fixture.A, TEXT("system_control"), Setting)), Refused);
	TestEqual(TEXT("positive control: a caller not held to paths is not refused it for that"),
		Code(Bridge(Owner, TEXT("system_control"), Setting)), Allowed);

	// A confined family: its preferences member saves the editor's preferences, its tab members change one window.
	const TSharedPtr<FJsonObject> Prefs = McpTestFields({ { TEXT("setting"), TEXT("preferences") }, { TEXT("category"), TEXT("Viewport") } });
	TestEqual(TEXT("the preferences member is refused, by the action the server resolved"),
		Code(Native(Fixture.A, TEXT("control_editor.configure_editor"), TEXT("set_preferences"), Prefs)), Refused);
	Prefs->SetStringField(TEXT("subAction"), TEXT("configure_editor"));
	TestEqual(TEXT("the preferences member is refused, by the family's name and its selector"),
		Code(Bridge(Fixture.A, TEXT("control_editor"), Prefs)), Refused);
	Prefs->SetStringField(TEXT("subAction"), TEXT("set_preferences"));
	TestEqual(TEXT("the preferences member is refused, by its old name"), Code(Bridge(Fixture.A, TEXT("control_editor"), Prefs)), Refused);
	const TSharedPtr<FJsonObject> Tab = McpTestFields({ { TEXT("setting"), TEXT("open_tab") }, { TEXT("tabId"), TEXT("OutputLog") } });
	TestEqual(TEXT("positive control: the family's tab member is not refused"),
		Code(Native(Fixture.A, TEXT("control_editor.configure_editor"), TEXT("open_editor_tab"), Tab)), Allowed);
	// A client's payload action names nothing to the gate: only the server's resolution and subAction do.
	Tab->SetStringField(TEXT("action"), TEXT("set_preferences"));
	Tab->SetStringField(TEXT("subAction"), TEXT("open_editor_tab"));
	TestEqual(TEXT("a payload action the bridge overwrites from subAction does not decide"),
		Code(Bridge(Fixture.A, TEXT("control_editor"), Tab)), Allowed);

	// A confined record's parameter: persist writes DefaultEngine.ini; sent as false it asks for nothing.
	const TSharedPtr<FJsonObject> Upscaler = McpTestFields({ { TEXT("upscaler"), TEXT("TSR") } });
	Upscaler->SetBoolField(TEXT("persist"), true);
	TestEqual(TEXT("configure_upscaler with persist is refused"),
		Code(Native(Fixture.A, TEXT("build_environment.configure_upscaler"), TEXT("configure_upscaler"), Upscaler)), Refused);
	Upscaler->SetBoolField(TEXT("persist"), false);
	TestEqual(TEXT("positive control: configure_upscaler with persist false is not"),
		Code(Native(Fixture.A, TEXT("build_environment.configure_upscaler"), TEXT("configure_upscaler"), Upscaler)), Allowed);

	// An extension record from before the field: refused when it changes something and names no content path.
	const TArray<FString> NoActions;
	TestEqual(TEXT("an extension record with no stance and no content path is refused"),
		McpPrequeueRecordPolicy::HeldCallerRefusal(Extension(TEXT(""), TEXT("name")), NoActions, nullptr), FString(TEXT("extension.held_caller_test")));
	TestTrue(TEXT("positive control: one that names a content path is left to the path checks"),
		McpPrequeueRecordPolicy::HeldCallerRefusal(Extension(TEXT(""), TEXT("assetPath")), NoActions, nullptr).IsEmpty());
	TestEqual(TEXT("a stance this build does not know is refused"),
		McpPrequeueRecordPolicy::HeldCallerRefusal(Extension(TEXT("partly"), TEXT("name")), NoActions, nullptr), FString(TEXT("extension.held_caller_test")));
	TestTrue(TEXT("positive control: a confined one is not"),
		McpPrequeueRecordPolicy::HeldCallerRefusal(Extension(TEXT("confined"), TEXT("name")), NoActions, nullptr).IsEmpty());

	// Console variables stay the caller's to set; Live Coding and Module compile or load native code.
	TestEqual(TEXT("Live Coding is refused to a held caller"), ConsoleCode(&Fixture.A, TEXT("LiveCoding.Compile")), Refused);
	TestEqual(TEXT("Module is refused to a held caller"), ConsoleCode(&Fixture.A, TEXT("module load MyGame")), Refused);
	TestTrue(TEXT("positive control: a console variable is not refused for that"),
		ConsoleCode(&Fixture.A, TEXT("r.ScreenPercentage 100")).IsEmpty());
	// A stats capture is a file outside content, and stopfile ends whichever capture runs; a stat group only draws.
	TestEqual(TEXT("stat startfile is refused to a held caller"), ConsoleCode(&Fixture.A, TEXT("stat  StartFile")), Refused);
	TestEqual(TEXT("stat stopfile is refused to a held caller"), ConsoleCode(&Fixture.A, TEXT("stat stopfile")), Refused);
	TestTrue(TEXT("positive control: stat fps is not"), ConsoleCode(&Fixture.A, TEXT("stat fps")).IsEmpty());
	TestNotEqual(TEXT("positive control: stat startfile is not refused for that to a caller not held to paths"),
		ConsoleCode(&Owner, TEXT("stat startfile")), Refused);
	TestNotEqual(TEXT("positive control: Live Coding is not refused for that to a caller not held to paths"),
		ConsoleCode(&Owner, TEXT("LiveCoding.Compile")), Refused);

	// The save slots in Saved/SaveGames are every caller's: a held caller audits its own SaveGame classes alone.
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (TestNotNull(TEXT("the subsystem is up"), Subsystem))
	{
		const FMcpCapturedResponse Own = AuditSaves(*Subsystem, &Fixture.A, TEXT(""), TEXT("whole-editor-saves-a"));
		const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
		TestTrue(TEXT("Team A's audit of its classes succeeds"), Own.bSuccess);
		TestTrue(TEXT("and reads no save file"), Own.Result.IsValid() && Own.Result->TryGetArrayField(TEXT("files"), Files) &&
			Files && Files->IsEmpty());
		TestEqual(TEXT("Team A asking for the save files is refused"),
			AuditSaves(*Subsystem, &Fixture.A, TEXT("files"), TEXT("whole-editor-saves-files-a")).ErrorCode, Refused);
		TestTrue(TEXT("positive control: the owner reads the save files"),
			AuditSaves(*Subsystem, nullptr, TEXT("files"), TEXT("whole-editor-saves-files-owner")).bSuccess);
	}
	return true;
}
#endif
