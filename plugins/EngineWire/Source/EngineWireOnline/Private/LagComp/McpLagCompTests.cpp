// Copyright (c) 2025 EngineWire Contributors

#include "LagComp/McpLagComp.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLagCompTest, "EngineWire.Online.LagCompensation.KnownAnswers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool LcHas(const TSharedPtr<FJsonObject>& Result, const TCHAR* Field, const TCHAR* Check)
{
	for (const TSharedPtr<FJsonValue>& Row : Result->GetArrayField(Field))
	{
		if (Row->AsObject()->GetStringField(TEXT("check")) == Check)
		{
			return true;
		}
	}
	return false;
}
} // namespace

bool FMcpLagCompTest::RunTest(const FString& Parameters)
{
	McpLagComp::FFacts Sound;
	Sound.bPredictionAvailable = Sound.bModeAvailable = Sound.bPrediction = Sound.bAsync = Sound.bGnmTimeDiscrepancy = true;
	Sound.StepMs = 1000.0 / 30.0;
	Sound.MaxLatencyMs = 1000.0;
	Sound.PhysicsActors = {{TEXT("Crate"), TEXT("resimulation"), false}, {TEXT("Ball"), TEXT("resimulation"), true}};
	TSharedPtr<FJsonObject> Result = McpLagComp::Verify(Sound);
	TestEqual(TEXT("prediction with async and resimulation is sound"), Result->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestEqual(TEXT("1000 ms at 30 Hz is 30 frames"), McpLagComp::HistoryFrames(Sound), 30);

	McpLagComp::FFacts Off = Sound;
	Off.bPrediction = false;
	Result = McpLagComp::Verify(Off);
	TestTrue(TEXT("resimulation without prediction"), LcHas(Result, TEXT("problems"), TEXT("resimulation_without_prediction")));
	TestTrue(TEXT("physics actors without prediction"), LcHas(Result, TEXT("notes"), TEXT("prediction_off")));

	McpLagComp::FFacts Sync = Sound;
	Sync.bAsync = false;
	TestTrue(TEXT("prediction without async physics"), LcHas(McpLagComp::Verify(Sync), TEXT("problems"), TEXT("prediction_without_async")));

	McpLagComp::FFacts Short = Sound;
	Short.MaxLatencyMs = 100.0;
	Short.TargetLatencyMs = 250.0;
	TestTrue(TEXT("100 ms of history for a 250 ms round trip"), LcHas(McpLagComp::Verify(Short), TEXT("problems"), TEXT("history_too_short")));
	Short.TargetLatencyMs = 90.0;
	TestFalse(TEXT("and enough for 90 ms"), LcHas(McpLagComp::Verify(Short), TEXT("problems"), TEXT("history_too_short")));

	McpLagComp::FFacts Trust = Sound;
	Trust.Characters = 1;
	Trust.ClientAuthority = {TEXT("Hero (bServerAcceptClientAuthoritativePosition)")};
	TestTrue(TEXT("a client trusted with its position"), LcHas(McpLagComp::Verify(Trust), TEXT("problems"), TEXT("client_authoritative_movement")));
	Trust.ClientAuthority.Reset();
	Trust.bGnmClientAuthoritative = true;
	Trust.bGnmTimeDiscrepancy = false;
	Result = McpLagComp::Verify(Trust);
	TestTrue(TEXT("the network manager trusting clients"), LcHas(Result, TEXT("problems"), TEXT("client_authoritative_movement")));
	TestTrue(TEXT("no time discrepancy detection"), LcHas(Result, TEXT("notes"), TEXT("time_discrepancy_off")));

	McpLagComp::FFacts Mixed = Sound;
	Mixed.PhysicsActors = {{TEXT("Crate"), TEXT("default"), false}, {TEXT("Ball"), TEXT("predictive_interpolation"), true}};
	Result = McpLagComp::Verify(Mixed);
	TestTrue(TEXT("two modes"), LcHas(Result, TEXT("notes"), TEXT("mixed_physics_modes")));
	TestTrue(TEXT("a physics pawn not resimulated"), LcHas(Result, TEXT("notes"), TEXT("pawn_not_resimulated")));

	McpLagComp::FFacts Stale = Sound;
	Stale.bHistoryCapture = Stale.bGameWorld = Stale.bRewindCheck = true;
	TestTrue(TEXT("history asked for but not kept by the running world"), LcHas(McpLagComp::Verify(Stale), TEXT("problems"), TEXT("history_not_running")));
	Stale.bRewindRunning = true;
	Stale.RewindFrames = 30;
	TestFalse(TEXT("and kept"), LcHas(McpLagComp::Verify(Stale), TEXT("problems"), TEXT("history_not_running")));

	McpLagComp::FRollback Run;
	Run.Recorded = 30;
	Run.AskedFrom = Run.RewoundTo = 20;
	Run.Resimulated = Run.ResimCompared = Run.HistoryChecked = 10;
	Run.TravelCm = 120.0;
	TestEqual(TEXT("a sound rollback"), McpLagComp::VerifyRollback(Run)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestFalse(TEXT("that left no body out says so of none"), McpLagComp::VerifyRollback(Run)->HasField(TEXT("leftOut")));
	Run.bLeftOut = true;
	TestTrue(TEXT("and one beside another team's level says its bodies were left out"), McpLagComp::VerifyRollback(Run)->HasField(TEXT("leftOut")));
	Run.ResimErrorCm = 3.0;
	Run.HistoryErrorCm = 2.0;
	Run.RewoundTo = 24;
	const TSharedPtr<FJsonObject> Broken = McpLagComp::VerifyRollback(Run);
	TestTrue(TEXT("resim diverges"), LcHas(Broken, TEXT("problems"), TEXT("resim_diverges")));
	TestTrue(TEXT("history mismatch"), LcHas(Broken, TEXT("problems"), TEXT("history_mismatch")));
	TestTrue(TEXT("history short"), LcHas(Broken, TEXT("problems"), TEXT("history_short")));
	Run = McpLagComp::FRollback();
	Run.Recorded = 30;
	TestTrue(TEXT("nothing resimulated"), LcHas(McpLagComp::VerifyRollback(Run), TEXT("problems"), TEXT("no_resim")));
	TestTrue(TEXT("bodies at rest"), LcHas(McpLagComp::VerifyRollback(Run), TEXT("notes"), TEXT("at_rest")));

	// A client that shows a target moving at 600 cm/s 80 ms behind the server: the rewind is found, and fixes the miss.
	TArray<McpLagComp::FTimedPos> Server, Client;
	for (int32 Frame = 0; Frame < 120; ++Frame)
	{
		const double At = Frame / 60.0;
		Server.Add({At, FVector(600.0 * At, 0.0, 0.0)});
		Client.Add({At, FVector(600.0 * FMath::Max(0.0, At - 0.08), 0.0, 0.0)});
	}
	McpLagComp::FCorrectionTrack Seen;
	McpLagComp::FitViewDelay(Server, Client, 1.0, Seen);
	TestTrue(TEXT("rewind 80 ms"), FMath::IsNearlyEqual(Seen.ViewDelayMs, 80.0, 1.0));
	TestTrue(TEXT("48 cm off at no rewind"), Seen.ViewErrorNowCm > 40.0);
	TestTrue(TEXT("on it after the rewind"), Seen.ViewErrorRewoundCm < 0.5);
	McpLagComp::FCorrections Corr;
	Corr.Tracks.Add(Seen);
	Corr.Tracks[0].ViewErrorRewoundCm = 30.0;
	TestTrue(TEXT("a view no rewind reproduces"), LcHas(McpLagComp::VerifyCorrections(Corr), TEXT("problems"), TEXT("view_not_rewindable")));

	TestEqual(TEXT("resimulation is 2"), McpLagComp::ModeValue(TEXT("resimulation")), 2);
	TestEqual(TEXT("an unknown mode"), McpLagComp::ModeValue(TEXT("rollback")), -1);
	TestEqual(TEXT("255 is none"), McpLagComp::ModeName(255), FString(TEXT("none")));
	return true;
}
#endif
