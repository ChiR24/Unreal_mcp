// McpPathGateWholeEditorTests.cpp — a caller held to content paths is refused, before anything is queued, what acts on
// the whole editor or project: a record whose stance is refused, a folded action or a parameter a confined record still
// refuses, an extension record that changes something and declares no stance or content path, and a console command that
// compiles or loads native code. The same calls from a caller not held to paths, and a confined record's other actions,
// are not refused for that reason. A held caller audits its own SaveGame classes, never every caller's save files, and is
// refused a stats capture by console. It leases only by path, and is told nothing of other callers' leases outside its
// paths: not whose a lease is, its note, its other targets, nor that one outside them was taken. It stops only a render
// its own start_render began, and its run of a recipe leaves the recipe file, every caller's, as it was.

#include "Core/Security/McpPrequeueGate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/Records/McpPrequeueRecordPolicy.h"
#include "Core/Swarm/McpLeases.h"
#include "Domains/ConsoleCommand/McpConsoleRefusal.h"
#include "Domains/Scripts/McpRecipeParts.h"
#include "Domains/Scripts/McpRecipes.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "HAL/FileManager.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "Misc/AutomationTest.h"
#include "Tests/McpTestFixtures.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#if MCP_HAS_MOVIE_RENDER_PIPELINE
#include "Domains/Sequence/MovieRender/McpSeqMRQCompletion.h"
#include "MoviePipelinePIEExecutor.h"
#endif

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

// system_control lease as Caller sends it, with one target when Target is not empty.
FMcpCapturedResponse LeaseCall(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal& Caller, const TCHAR* Op,
                               const FString& Target, const FString& Id)
{
	const TSharedPtr<FJsonObject> Payload = McpTestFields({ { TEXT("subAction"), TEXT("lease") }, { TEXT("op"), Op } });
	if (!Target.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> Targets;
		Targets.Add(MakeShared<FJsonValueString>(Target));
		Payload->SetArrayField(TEXT("targets"), Targets);
	}
	McpPrequeueGate::RememberRequestPrincipal(Id, Caller);
	const FMcpCapturedResponse Reply =
		McpCaptureResponse(Id, [&] { Subsystem.RunHandlerInProcess(Id, TEXT("system_control"), Payload, nullptr); }, false);
	McpPrequeueGate::ForgetRequestPrincipal(Id);
	return Reply;
}

// What lease list shows Caller: its message and the number of rows.
FString LeasesShown(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal& Caller, const FString& Id)
{
	const FMcpCapturedResponse Reply = LeaseCall(Subsystem, Caller, TEXT("list"), FString(), Id);
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	const int32 Count = Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("leases"), Rows) && Rows ? Rows->Num() : -1;
	return FString::Printf(TEXT("%s (%d rows)"), *Reply.Message, Count);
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

	// Another caller's lease outside Team A's paths leaves what Team A is shown unchanged; one over its folder is shown
	// without holder, note or the targets outside its paths.
	McpLeases::FLease OnB, OnRoot;
	TArray<McpLeases::FLease> Conflicts;
	const FString Note = TEXT("moving TeamB props");
	const FString ShownBefore = Subsystem ? LeasesShown(*Subsystem, Fixture.A, TEXT("whole-editor-leases-before")) : FString();
	TestTrue(TEXT("the owner leases Team B's folder and a label"),
		McpLeases::Acquire(Owner.Identity, { Fixture.TeamB, TEXT("actor:Rock") }, 60.0, Note, OnB, Conflicts));
	TestFalse(TEXT("Team A is shown nothing of a lease outside its paths"), McpLeases::ToJsonFor(OnB, Fixture.A).IsValid());
	TestTrue(TEXT("positive control: the owner is shown its own lease whole"), McpLeases::ToJsonFor(OnB, Owner)->HasField(TEXT("note")));
	if (Subsystem)
	{
		TestEqual(TEXT("Team A's lease list and its count are the same as before that lease"),
			LeasesShown(*Subsystem, Fixture.A, TEXT("whole-editor-leases-after")), ShownBefore);
		TestNotEqual(TEXT("positive control: the owner's list shows it"),
			LeasesShown(*Subsystem, Owner, TEXT("whole-editor-leases-owner")), ShownBefore);
		TestEqual(TEXT("Team A is refused a lease on an actor label, which names actors in every level"),
			LeaseCall(*Subsystem, Fixture.A, TEXT("acquire"), TEXT("actor:Rock"), TEXT("whole-editor-lease-label")).ErrorCode, Refused);
		TestTrue(TEXT("positive control: Team A leases a folder of its own"),
			LeaseCall(*Subsystem, Fixture.A, TEXT("acquire"), Fixture.TeamA + TEXT("/Leased"), TEXT("whole-editor-lease-own")).bSuccess);
		McpLeases::Release(Fixture.A.Identity, FString());
	}
	TestTrue(TEXT("the owner leases the folder above both teams"),
		McpLeases::Acquire(Owner.Identity, { Fixture.Root }, 60.0, Note, OnRoot, Conflicts));
	const TSharedPtr<FJsonObject> Shown = McpLeases::ToJsonFor(OnRoot, Fixture.A);
	TestTrue(TEXT("Team A is shown a lease over its folder, without holder or note"), Shown.IsValid() &&
		Shown->GetStringField(TEXT("holder")) == TEXT("another caller") && !Shown->HasField(TEXT("note")));
	const FString Why = McpLeases::Refusal(Fixture.A, McpTestFields({ { TEXT("assetPath"), Fixture.TeamA + TEXT("/M_Leased") } }));
	TestTrue(TEXT("Team A's write under that lease is refused, naming neither holder nor note"),
		!Why.IsEmpty() && !Why.Contains(Owner.Identity) && !Why.Contains(Note));
	McpLeases::Release(Owner.Identity, FString());

	// The recipe file is every caller's: Team A's run of a recipe leaves it as it was, the owner's stamps it verified.
	const FString RecipeName = TEXT("McpPathGateWholeEditorRecipe");
	const FString RecipeScript = TEXT("(return 1)");
	if (TestTrue(TEXT("the test recipe is written"), McpRecipes::RecipeParts::Store(RecipeName,
		McpTestFields({ { TEXT("name"), RecipeName }, { TEXT("script"), RecipeScript } }))))
	{
		{
			const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
			McpRecipes::RecipeParts::StampWhenRun(RecipeName, RecipeScript)(true);
		}
		const TSharedPtr<FJsonObject> AfterHeldRun = McpRecipes::Load(RecipeName);
		TestTrue(TEXT("Team A's run of a recipe does not write the recipe file"),
			AfterHeldRun.IsValid() && !AfterHeldRun->HasField(TEXT("verified")));
		{
			const McpCapabilityPrincipal::FActiveRequestScope Scope(&Owner);
			McpRecipes::RecipeParts::StampWhenRun(RecipeName, RecipeScript)(true);
		}
		const TSharedPtr<FJsonObject> AfterOwnerRun = McpRecipes::Load(RecipeName);
		TestTrue(TEXT("positive control: the owner's run stamps it verified"),
			AfterOwnerRun.IsValid() && AfterOwnerRun->HasField(TEXT("verified")));
		IFileManager::Get().Delete(*McpRecipes::RecipeParts::PathOf(RecipeName));
	}

#if MCP_HAS_MOVIE_RENDER_PIPELINE
	// The editor runs one render for every caller: a held caller may stop only one its own start_render began.
	UMoviePipelineExecutorBase* Render = NewObject<UMoviePipelinePIEExecutor>();
	const TSharedRef<McpSequenceMovieRender::FRenderWaitState> Wait = MakeShared<McpSequenceMovieRender::FRenderWaitState>();
	bool bTaken = false;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.B);
		bTaken = McpSequenceMovieRender::TryAcquireRenderStartOwnership(Render, Wait);
	}
	if (TestTrue(TEXT("Team B's start_render takes the render"), bTaken))
	{
		TestFalse(TEXT("Team A may not stop Team B's render"), McpSequenceMovieRender::MayStopRender(&Fixture.A, Render));
		TestTrue(TEXT("positive control: Team B may stop its own"), McpSequenceMovieRender::MayStopRender(&Fixture.B, Render));
		TestTrue(TEXT("positive control: a caller not held to paths may stop it"),
			McpSequenceMovieRender::MayStopRender(&Owner, Render));
		McpSequenceMovieRender::DiscardPreparedRenderStart(Render, Wait);
	}
	TestFalse(TEXT("Team B may not stop a render start_render did not begin (the queue window's)"),
		McpSequenceMovieRender::MayStopRender(&Fixture.B, Render));
#endif
	return true;
}
#endif
