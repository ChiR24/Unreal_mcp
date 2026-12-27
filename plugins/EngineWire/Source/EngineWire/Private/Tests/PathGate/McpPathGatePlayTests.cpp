#include "Domains/Play/McpPlayGuard.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpWriteBarrier.h"
#include "Dom/JsonObject.h"
#include "Domains/Play/McpPlaySession.h"
#include "Domains/Play/Through/McpPlayThroughRun.h"
#include "Editor.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Foundation/Viewport/McpViewPin.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Tests/AutomationCommon.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "Widgets/SViewport.h"

// A Play session as a caller held to paths reaches it. The level open in the editor lies outside Team A's folder, so a
// Play of it is withheld from Team A: Team A cannot start one, end, eject, pause, re-time, redraw or feed the one the
// owner runs, nor load a level over it, and its key and pointer input reach none of the editor's windows. A level
// streamed into the editor's world is not refused as one that reaches the session. A caller held to the open map's
// folder and an unrestricted caller are not refused.
namespace McpPathGatePlayTest
{
TSharedPtr<FJsonObject> ActionBody(const TCHAR* Action)
{
	const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
	Each->SetStringField(TEXT("action"), Action);
	return Each;
}

TSharedPtr<FJsonObject> InputBody(const TCHAR* Type, double X = 0.0, double Y = 0.0)
{
	const TSharedPtr<FJsonObject> Each = ActionBody(TEXT("simulate_input"));
	Each->SetStringField(TEXT("type"), Type);
	Each->SetStringField(TEXT("key"), TEXT("W"));
	Each->SetNumberField(TEXT("x"), X);
	Each->SetNumberField(TEXT("y"), Y);
	return Each;
}

// Tool's call as Caller through the in-process dispatch entry (a script step's), its reply captured.
FMcpCapturedResponse RunAs(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Tool,
	const TSharedPtr<FJsonObject>& Body)
{
	static int32 Count = 0;
	const FString Id = FString::Printf(TEXT("path-gate-play-%d"), ++Count);
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&]() { Bridge.RunHandlerInProcess(Id, Tool, Body, nullptr); }, false);
}

// Refused as a path, saying only why: never that no session runs, nor that Play ended or is already running.
void ExpectWithheld(FAutomationTestBase& Test, const FString& What, const FMcpCapturedResponse& Reply)
{
	Test.TestTrue(What + TEXT(" is answered as a failure"), Reply.bCaptured && !Reply.bSuccess);
	Test.TestEqual(What + TEXT(" is refused as a path"), Reply.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	Test.TestEqual(What + TEXT(" says only why"), Reply.Message, FString(McpHandlerUtils::WithheldEditorMessage));
}

FString GuardFor(const FMcpCapabilityPrincipal* Caller, const TCHAR* Tool, const TSharedPtr<FJsonObject>& Body)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpPlayGuard::Refusal(Tool, Body);
}

// What a refused call would have changed in the running session, taken before and compared after a few frames.
struct FSessionState
{
	bool bRunning = false;
	bool bSimulating = false;
	bool bFixedStep = false;
	bool bPaused = false;
	int32 ViewMode = -1;
	bool bKeyDown = false;
	uint64 Frame = 0;

	static FSessionState Now()
	{
		FSessionState State;
		UWorld* Play = McpHandlerUtils::GetPlayWorld(); // no caller: the session as it is
		const UGameViewportClient* Game = Play ? Play->GetGameViewport() : nullptr;
		const APlayerController* Player = Play ? Play->GetFirstPlayerController() : nullptr;
		State.bRunning = McpHandlerUtils::IsPlaySessionRunning();
		State.bSimulating = GEditor->bIsSimulatingInEditor;
		State.bFixedStep = FApp::UseFixedTimeStep();
		State.bPaused = Play && Play->IsPaused();
		State.ViewMode = Game ? Game->ViewModeIndex : -1;
		State.bKeyDown = Player && Player->IsInputKeyDown(EKeys::W);
		State.Frame = GFrameCounter;
		return State;
	}
};
} // namespace McpPathGatePlayTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGatePlaySessionTest, "EngineWire.PathGate.PlaySession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPathGatePlaySessionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGatePlayTest;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* Open = McpHandlerUtils::GetEditorWorld();
	if (!Bridge || !Open || McpHandlerUtils::IsPlaySessionRunning() || GEditor->IsPlaySessionRequestQueued())
	{
		AddError(TEXT("Needs the editor, its subsystem, an open level and no Play session."));
		return false;
	}
	const TSharedRef<FMcpPathGateFixture> Fixture = MakeShared<FMcpPathGateFixture>();
	const TSharedRef<FMcpCapabilityPrincipal> Own = MakeShared<FMcpCapabilityPrincipal>(Fixture->A);
	Own->AllowedPathPrefixes = {FPackageName::GetLongPackagePath(Open->GetOutermost()->GetName())};
	const FMcpCapabilityPrincipal* const A = &Fixture->A;

	// No session: Team A starts none of a level it may not see, and none of the editor's windows takes its input.
	const TSharedPtr<FJsonObject> Play = ActionBody(TEXT("play"));
	ExpectWithheld(*this, TEXT("play"), RunAs(*Bridge, A, TEXT("control_editor"), Play));
	TestFalse(TEXT("and no Play is asked for"), GEditor->IsPlaySessionRequestQueued());
	const TSharedPtr<FJsonObject> Sample = ActionBody(TEXT("sample_motion"));
	Sample->SetBoolField(TEXT("startPlay"), true);
	ExpectWithheld(*this, TEXT("sample_motion startPlay"), RunAs(*Bridge, A, TEXT("control_actor"), Sample));
	TestFalse(TEXT("nor by sample_motion"), GEditor->IsPlaySessionRequestQueued());
	if (GEditor->IsPlaySessionRequestQueued())
	{
		GEditor->CancelRequestPlaySession();
	}
	ExpectWithheld(*this, TEXT("a key the editor would take"), RunAs(*Bridge, A, TEXT("control_editor"), InputBody(TEXT("key_down"))));
	ExpectWithheld(*this, TEXT("its release"), RunAs(*Bridge, A, TEXT("control_editor"), InputBody(TEXT("key_up"))));
	ExpectWithheld(*this, TEXT("a click on an editor window"), RunAs(*Bridge, A, TEXT("control_editor"), InputBody(TEXT("mouse_click"), 8, 8)));
	ExpectWithheld(*this, TEXT("a pointer move over one"), RunAs(*Bridge, A, TEXT("control_editor"), InputBody(TEXT("mouse_move"), 8, 8)));
	TestEqual(TEXT("a caller held to the open map's folder may start Play"), GuardFor(&*Own, TEXT("control_editor"), Play), FString());
	TestEqual(TEXT("so may an unrestricted caller"), GuardFor(nullptr, TEXT("control_editor"), Play), FString());
	TestEqual(TEXT("an action that does not reach a session is not refused here"),
		GuardFor(A, TEXT("control_editor"), ActionBody(TEXT("screenshot"))), FString());

	// The owner's session of the open level, which Team A may not see.
	McpPlaySession::RequestPlay();
	const double Until = FPlatformTime::Seconds() + 60.0;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until]() {
		const UWorld* Session = McpHandlerUtils::GetPlayWorld();
		if (!(Session && Session->HasBegunPlay()) && FPlatformTime::Seconds() < Until)
		{
			return false;
		}
		TestTrue(TEXT("the owner's Play began"), Session && Session->HasBegunPlay());
		return true;
	}));
	const TSharedRef<FSessionState> Before = MakeShared<FSessionState>();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Bridge, Fixture, Own, Before]() {
		const FMcpCapabilityPrincipal* const Held = &Fixture->A;
		*Before = FSessionState::Now();
		if (!Before->bRunning)
		{
			return true;
		}
		const TSharedPtr<FJsonObject> Fixed = ActionBody(TEXT("set_fixed_delta_time"));
		Fixed->SetNumberField(TEXT("deltaTime"), 0.05);
		const TSharedPtr<FJsonObject> Mode = ActionBody(TEXT("set_view_mode"));
		Mode->SetStringField(TEXT("viewMode"), TEXT("Unlit"));
		UWorld* Session = McpHandlerUtils::GetPlayWorld();
		UGameViewportClient* Game = Session ? Session->GetGameViewport() : nullptr;
		const TSharedPtr<SViewport> Widget = Game ? Game->GetGameViewportWidget() : nullptr;
		const FGeometry Geometry = Widget.IsValid() ? Widget->GetCachedGeometry() : FGeometry();
		const FVector2D Centre = Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize()) * 0.5);
		ExpectWithheld(*this, TEXT("stop"), RunAs(*Bridge, Held, TEXT("control_editor"), ActionBody(TEXT("stop"))));
		ExpectWithheld(*this, TEXT("eject"), RunAs(*Bridge, Held, TEXT("control_editor"), ActionBody(TEXT("eject"))));
		ExpectWithheld(*this, TEXT("possess"), RunAs(*Bridge, Held, TEXT("control_editor"), ActionBody(TEXT("possess"))));
		ExpectWithheld(*this, TEXT("pause"), RunAs(*Bridge, Held, TEXT("control_editor"), ActionBody(TEXT("pause"))));
		ExpectWithheld(*this, TEXT("set_fixed_delta_time"), RunAs(*Bridge, Held, TEXT("control_editor"), Fixed));
		ExpectWithheld(*this, TEXT("set_view_mode"), RunAs(*Bridge, Held, TEXT("control_editor"), Mode));
		ExpectWithheld(*this, TEXT("play while it runs"), RunAs(*Bridge, Held, TEXT("control_editor"), ActionBody(TEXT("play"))));
		ExpectWithheld(*this, TEXT("sample_motion"), RunAs(*Bridge, Held, TEXT("control_actor"), ActionBody(TEXT("sample_motion"))));
		ExpectWithheld(*this, TEXT("play_through"), RunAs(*Bridge, Held, TEXT("control_editor"), ActionBody(TEXT("play_through"))));
		{
			McpPlayThrough::FRun Run;
			Run.StartReal = Run.LastReal = FPlatformTime::Seconds();
			Run.World = McpHandlerUtils::GetEditorWorld(); // the admitted world differs before the first sample
			const McpCapabilityPrincipal::FActiveRequestScope Scope(&*Own);
			TestEqual(TEXT("a different first world is not adopted"), McpPlayThrough::Step(Run), FString(TEXT("level_changed")));
			TestTrue(TEXT("nothing sampled"), Run.Path.IsEmpty() && Run.Levels.IsEmpty());
		}
		ExpectWithheld(*this, TEXT("a key into its game"), RunAs(*Bridge, Held, TEXT("control_editor"), InputBody(TEXT("key_down"))));
		ExpectWithheld(*this, TEXT("a click on its viewport"),
			RunAs(*Bridge, Held, TEXT("control_editor"), InputBody(TEXT("mouse_click"), Centre.X, Centre.Y)));
		TestEqual(TEXT("a caller held to the open map's folder reaches the session"),
			GuardFor(&*Own, TEXT("control_editor"), ActionBody(TEXT("stop"))), FString());
		TestEqual(TEXT("so does an unrestricted caller"), GuardFor(nullptr, TEXT("control_editor"), ActionBody(TEXT("stop"))), FString());
		// A level streamed in is added to the editor's world and loads nothing over the session, so it is not refused here
		// (its handler judges it, as add_sublevel's does); one loaded over the session is, and open_level never streams.
		const TSharedPtr<FJsonObject> Streamed = ActionBody(TEXT("load"));
		Streamed->SetBoolField(TEXT("streaming"), true);
		TestEqual(TEXT("a level streamed into the editor's world is not refused here"), GuardFor(Held, TEXT("manage_level"), Streamed), FString());
		TestEqual(TEXT("one loaded over the session is"),
			GuardFor(Held, TEXT("manage_level"), ActionBody(TEXT("load_level"))), FString(McpHandlerUtils::WithheldEditorMessage));
		Streamed->SetStringField(TEXT("action"), TEXT("open_level"));
		TestEqual(TEXT("as is one opened, streaming or not"),
			GuardFor(Held, TEXT("control_editor"), Streamed), FString(McpHandlerUtils::WithheldEditorMessage));

		// A handler's own "no session" for a withheld session is replaced by the reason alone.
		const FString Id = TEXT("path-gate-play-explain");
		McpPrequeueGate::RememberRequestPrincipal(Id, *Held);
		McpUndoLedger::Begin(Id);
		{
			const McpCapabilityPrincipal::FActiveRequestScope Scope(Held);
			const McpWriteBarrier::FScope Barrier(Id);
			McpHandlerUtils::GetPlayWorld();
		}
		McpUndoLedger::Flush();
		McpUndoLedger::End();
		FString Message = TEXT("No active PIE session. Start Play In Editor first.");
		FString Code = TEXT("NO_ACTIVE_SESSION");
		TestTrue(TEXT("the session was withheld from the request"), McpPrequeueGate::IsRequestWithheld(Id));
		McpPrequeueGate::ForgetRequestPrincipal(Id);
		McpWriteBarrier::ExplainWithheld(false, Message, Code, nullptr);
		TestEqual(TEXT("as a path refusal"), Code, FString(TEXT("PATH_NOT_PERMITTED")));
		TestEqual(TEXT("saying only why"), Message, FString(McpHandlerUtils::WithheldEditorMessage));

		// Latent work keeps the level viewport only while it shows the world judged at its start.
		if (FEditorViewportClient* Client = GetActiveEditorViewportClientForMcp())
		{
			FMcpViewPin Pin(Client);
			TestTrue(TEXT("a pinned view is still the one judged"), Pin.Still());
			Pin.World = Client->GetWorld() == Session ? nullptr : Session; // another world, or one gone
			TestFalse(TEXT("not once its client shows another world"), Pin.Still());
			TestTrue(TEXT("though its client may still be put back"), Pin.Open());
		}
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Before]() {
		if (Before->bRunning && GFrameCounter < Before->Frame + 5) // what a handler asks the engine for takes a frame or two
		{
			return false;
		}
		if (!Before->bRunning)
		{
			GEditor->CancelRequestPlaySession(); // a Play that never began is not left to begin later
			return true;
		}
		const FSessionState After = FSessionState::Now();
		TestTrue(TEXT("the session still runs"), After.bRunning);
		TestTrue(TEXT("it was not switched to Simulate"), After.bSimulating == Before->bSimulating);
		TestTrue(TEXT("its step was not fixed"), After.bFixedStep == Before->bFixedStep);
		TestTrue(TEXT("it was not paused"), After.bPaused == Before->bPaused);
		TestEqual(TEXT("its view mode is as it was"), After.ViewMode, Before->ViewMode);
		TestFalse(TEXT("no key is held down in it"), After.bKeyDown);
		GEditor->RequestEndPlayMap();
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until]() {
		return !McpHandlerUtils::IsPlaySessionRunning() || FPlatformTime::Seconds() > Until + 30.0;
	}));
	return true;
}
#endif
