// Copyright (c) 2025 EngineWire Contributors
//
// The checks on a project's lag compensation and rollback, from what was read.

#include "LagComp/McpLagComp.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpLagComp
{
int32 HistoryFrames(const FFacts& Facts)
{
	// In float, as the engine counts it from its float settings (UPhysicsSettings::GetPhysicsHistoryCount).
	const float StepSeconds = static_cast<float>(Facts.StepMs / 1000.0);
	return StepSeconds > 0.0f ? FMath::Max(1, FMath::CeilToInt(0.001f * static_cast<float>(Facts.MaxLatencyMs) / StepSeconds)) : 0;
}

TSharedPtr<FJsonObject> Verify(const FFacts& Facts)
{
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	TArray<FString> ResimNoPrediction, PawnsNotPredicted;
	TSet<FString> Modes;
	for (const FPhysicsActor& Each : Facts.PhysicsActors)
	{
		Modes.Add(Each.Mode);
		if (Each.Mode == TEXT("resimulation") && !Facts.bPrediction)
		{
			ResimNoPrediction.Add(Each.Name);
		}
		if (Each.bPawn && Each.Mode != TEXT("resimulation") && Facts.bModeAvailable)
		{
			PawnsNotPredicted.Add(FString::Printf(TEXT("%s (%s)"), *Each.Name, *Each.Mode));
		}
	}
	const int32 Frames = HistoryFrames(Facts);
	const double HistoryMs = Frames * Facts.StepMs;
	const bool bHistory = Facts.bPrediction || Facts.bHistoryCapture;

	McpFindings::Finding(Problems, TEXT("resimulation_without_prediction"), ResimNoPrediction.Num(),
		TEXT("Replicated with Resimulation while Physics Prediction is off: no physics history is kept to rewind to, so the server's corrections are never resimulated. Turn on Physics Prediction (bEnablePhysicsPrediction)."),
		ResimNoPrediction);
	McpFindings::Finding(Problems, TEXT("prediction_without_async"), Facts.bPrediction && !Facts.bAsync ? 1 : 0,
		TEXT("Physics Prediction is on but physics does not tick async (bTickPhysicsAsync): without fixed steps client and server physics ticks cannot be matched and no history is kept to rewind."));
	McpFindings::Finding(Problems, TEXT("history_too_short"), bHistory && Facts.TargetLatencyMs > 0.0 && HistoryMs < Facts.TargetLatencyMs ? 1 : 0,
		FString::Printf(TEXT("The physics history spans %d frames of %.2f ms (%.0f ms, from MaxSupportedLatencyPrediction %.0f ms) but the game must survive %.0f ms of round trip: a correction from further back finds no state to rewind to. Raise MaxSupportedLatencyPrediction."),
			Frames, Facts.StepMs, HistoryMs, Facts.MaxLatencyMs, Facts.TargetLatencyMs));
	TArray<FString> Trusted = Facts.ClientAuthority;
	if (Facts.bGnmClientAuthoritative)
	{
		Trusted.Add(TEXT("GameNetworkManager (ClientAuthorativePosition)"));
	}
	McpFindings::Finding(Problems, TEXT("client_authoritative_movement"), Trusted.Num(),
		TEXT("The server takes the client's word for where it moved (or ignores its move errors), so it no longer checks moves against its own and lag compensation has no authority: speed and teleport cheats pass. Clear bServerAcceptClientAuthoritativePosition and bIgnoreClientMovementErrorChecksAndCorrection, and GameNetworkManager ClientAuthorativePosition."),
		Trusted);
	McpFindings::Finding(Problems, TEXT("history_not_running"),
		Facts.bRewindCheck && Facts.bGameWorld && Facts.bHistoryCapture && Facts.bAsync && (!Facts.bRewindRunning || Facts.RewindFrames < Frames) ? 1 : 0,
		FString::Printf(TEXT("The running game's physics keeps %s, short of the %d frames the settings ask for: physics history is set up when a world starts, so restart Play."),
			Facts.bRewindRunning ? *FString::Printf(TEXT("%d frames of history"), Facts.RewindFrames) : TEXT("no history"), Frames));

	const TSharedPtr<FJsonObject> Delivery = Facts.TargetLatencyMs > 0.0 && Facts.bDeliveryKnown && Facts.StepMs > 0.0 ? CheckDelivery(Facts, Problems) : nullptr;

	McpFindings::Finding(Notes, TEXT("prediction_off"), !Facts.bPrediction && Facts.bPredictionAvailable ? Facts.PhysicsActors.Num() : 0,
		TEXT("Replicated physics actors with Physics Prediction off: clients see them where the server had them a round trip ago, and the local pawn's pushes on them are corrected back."));
	McpFindings::Finding(Notes, TEXT("pawn_not_resimulated"), PawnsNotPredicted.Num(),
		TEXT("A physics-simulated pawn not replicated with Resimulation: it is not forward predicted, so its own player feels the round trip on every input (the engine's advice is Resimulation for physics pawns and what they touch)."),
		PawnsNotPredicted);
	McpFindings::Finding(Notes, TEXT("mixed_physics_modes"), Modes.Num() > 1 ? Modes.Num() : 0,
		TEXT("Replicated physics actors use different physics replication modes; physics objects that interact should share one."),
		Modes.Array());
	McpFindings::Finding(Notes, TEXT("history_capture_everywhere"), Facts.bHistoryCapture ? 1 : 0,
		TEXT("bEnablePhysicsHistoryCapture caches physics history on the server and every client; Physics Prediction alone keeps it only on clients that need it. Keep it for a custom resimulation."));
	McpFindings::Finding(Notes, TEXT("time_discrepancy_off"), Facts.Characters > 0 && !Facts.bGnmTimeDiscrepancy ? Facts.Characters : 0,
		TEXT("GameNetworkManager bMovementTimeDiscrepancyDetection is off: the server does not notice a client sending more movement time than passed (speed hacks)."));
	McpFindings::Finding(Notes, TEXT("prediction_unavailable"), !Facts.bPredictionAvailable ? 1 : 0,
		TEXT("This engine has no networked Physics Prediction settings: physics replicates without rollback."));

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetBoolField(TEXT("physicsPrediction"), Facts.bPrediction);
	Out->SetBoolField(TEXT("historyCapture"), Facts.bHistoryCapture);
	Out->SetBoolField(TEXT("asyncPhysics"), Facts.bAsync);
	Out->SetNumberField(TEXT("fixedStepMs"), Facts.StepMs);
	Out->SetNumberField(TEXT("maxLatencyMs"), Facts.MaxLatencyMs);
	Out->SetNumberField(TEXT("historyFrames"), Frames);
	Out->SetNumberField(TEXT("historyMs"), HistoryMs);
	if (Facts.TargetLatencyMs > 0.0)
	{
		Out->SetNumberField(TEXT("targetLatencyMs"), Facts.TargetLatencyMs);
	}
	if (Delivery)
	{
		Out->SetObjectField(TEXT("inputDelivery"), Delivery);
	}
	TArray<TSharedPtr<FJsonValue>> Actors;
	for (const FPhysicsActor& Each : Facts.PhysicsActors)
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("actor"), Each.Name);
		Row->SetStringField(TEXT("mode"), Each.Mode);
		Row->SetBoolField(TEXT("pawn"), Each.bPawn);
		Actors.Add(MakeShared<FJsonValueObject>(Row));
	}
	Out->SetArrayField(TEXT("physicsActors"), Actors);
	Out->SetNumberField(TEXT("characters"), Facts.Characters);
	if (Facts.bGameWorld && Facts.bRewindCheck)
	{
		Out->SetBoolField(TEXT("rewindRunning"), Facts.bRewindRunning);
		Out->SetNumberField(TEXT("rewindFrames"), Facts.RewindFrames);
	}
	return Out;
}
TSharedPtr<FJsonObject> VerifyRollback(const FRollback& Run)
{
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	const bool bResimmed = Run.Resimulated > 0 && Run.ResimCompared > 0;
	McpFindings::Finding(Problems, TEXT("no_resim"), bResimmed ? 0 : 1, TEXT("The rewind was asked for but the solver did not resimulate: nothing in this game rolls physics back."));
	McpFindings::Finding(Problems, TEXT("history_mismatch"), Run.HistoryErrorCm > Run.ToleranceCm ? 1 : 0,
		FString::Printf(TEXT("The rewind history holds states up to %.3f cm from what the bodies were at those steps (%d body-steps over the tolerance): a rollback starts from the wrong past."), Run.HistoryErrorCm, Run.HistoryMismatched),
		{FString::Printf(TEXT("%s at step %d"), *Run.HistoryWorstActor, Run.HistoryWorstFrame)});
	const bool bSyncWorse = Run.SyncErrorCm > Run.ResimErrorCm;
	McpFindings::Finding(Problems, TEXT("resim_diverges"), bResimmed && FMath::Max(Run.ResimErrorCm, Run.SyncErrorCm) > Run.ToleranceCm ? 1 : 0,
		FString::Printf(TEXT("Resimulating from a rewound step ends up to %.3f cm from the steps it replays: the simulation is not deterministic under rollback, so corrections pop."), FMath::Max(Run.ResimErrorCm, Run.SyncErrorCm)),
		{bSyncWorse ? FString::Printf(TEXT("%s at step %d (SyncTest round %d: rolled back to step %d, resimulated steps %d to %d; the step before ran %.2f ms forward, %.2f ms resimulated; %d resimulated steps of another length)"), *Run.SyncWorstActor,
			Run.SyncWorstFrame, Run.SyncWorstRound, Run.SyncWorstFrom, Run.SyncWorstFirst, Run.SyncWorstLast, Run.SyncWorstForwardDtMs, Run.SyncWorstResimDtMs, Run.SyncDtDiffer)
			: FString::Printf(TEXT("%s at step %d"), *Run.WorstActor, Run.WorstFrame)});
	McpFindings::Finding(Problems, TEXT("history_unchecked"), Run.Recorded > 0 && Run.HistoryChecked == 0 ? 1 : 0,
		TEXT("No recorded step lay inside the rewind history when it was read, so the history was never compared with what the bodies were: raise MaxSupportedLatencyPrediction (configure_lag_compensation maxLatencyMs) or record fewer frames."));
	McpFindings::Finding(Problems, TEXT("history_short"), Run.RewoundTo > Run.AskedFrom && Run.AskedFrom >= 0 ? 1 : 0,
		FString::Printf(TEXT("Asked to rewind to step %d, the history only reached step %d."), Run.AskedFrom, Run.RewoundTo));
	// A late input is lost when it was never applied, or when the shift it should make (beyond the tolerance) does not show
	// at half its size; one predicted within the tolerance cannot be told from noise, and is only noted.
	const bool bLateMeasurable = Run.LateExpectedCm > Run.ToleranceCm;
	McpFindings::Finding(Problems, TEXT("late_input_ignored"), Run.bLate && bResimmed && (!Run.bLateApplied || (bLateMeasurable && Run.LateEffectCm < 0.5 * Run.LateExpectedCm)) ? 1 : 0,
		FString::Printf(TEXT("A late input on %s replayed from the rewound step moved it only %.3f cm (predicted %.3f cm): the resimulation does not take corrections, so late inputs are lost."), *Run.LateActor, Run.LateEffectCm, Run.LateExpectedCm));
	McpFindings::Finding(Notes, TEXT("late_input_too_small"), Run.bLate && bResimmed && Run.bLateApplied && !bLateMeasurable ? 1 : 0,
		FString::Printf(TEXT("The late input on %s should move it only %.3f cm, within the tolerance: whether the resimulation took it cannot be told. Give a larger deltaVelocity."), *Run.LateActor, Run.LateExpectedCm));
	McpFindings::Finding(Notes, TEXT("at_rest"), Run.Recorded > 0 && Run.TravelCm <= Run.ToleranceCm ? 1 : 0,
		TEXT("No body moved over the recorded steps: matching states prove nothing about a rollback in motion. Test while they move."));
	McpFindings::Finding(Notes, TEXT("timed_out"), Run.bTimedOut ? 1 : 0, TEXT("The test stopped at its time limit; the numbers cover the steps it saw."));
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetNumberField(TEXT("bodies"), Run.Bodies);
	Out->SetNumberField(TEXT("framesRecorded"), Run.Recorded);
	Out->SetNumberField(TEXT("firstFrame"), Run.FirstFrame);
	Out->SetNumberField(TEXT("rewoundTo"), Run.RewoundTo);
	Out->SetNumberField(TEXT("framesResimulated"), Run.Resimulated);
	Out->SetNumberField(TEXT("historyFramesChecked"), Run.HistoryChecked);
	Out->SetNumberField(TEXT("historyErrorCm"), McpFindings::Round(Run.HistoryErrorCm, 0.001));
	Out->SetNumberField(TEXT("resimFramesCompared"), Run.ResimCompared);
	Out->SetNumberField(TEXT("resimErrorCm"), McpFindings::Round(Run.ResimErrorCm, 0.001));
	Out->SetNumberField(TEXT("syncRounds"), Run.SyncRounds);
	Out->SetNumberField(TEXT("syncStepsCompared"), Run.SyncCompared);
	Out->SetNumberField(TEXT("syncErrorCm"), McpFindings::Round(Run.SyncErrorCm, 0.001));
	Out->SetNumberField(TEXT("toleranceCm"), Run.ToleranceCm);
	Out->SetNumberField(TEXT("travelCm"), McpFindings::Round(Run.TravelCm, 0.01));
	if (Run.bLeftOut)
	{
		Out->SetStringField(TEXT("leftOut"), McpHandlerUtils::LeftOutMessage);
	}
	if (Run.bLate)
	{
		const TSharedPtr<FJsonObject> Late = MakeShared<FJsonObject>();
		Late->SetStringField(TEXT("actor"), Run.LateActor);
		Late->SetArrayField(TEXT("deltaVCmS"), {MakeShared<FJsonValueNumber>(Run.LateDvCmS.X), MakeShared<FJsonValueNumber>(Run.LateDvCmS.Y), MakeShared<FJsonValueNumber>(Run.LateDvCmS.Z)});
		Late->SetBoolField(TEXT("applied"), Run.bLateApplied);
		Late->SetNumberField(TEXT("appliedAtFrame"), Run.RewoundTo);
		Late->SetNumberField(TEXT("effectCm"), McpFindings::Round(Run.LateEffectCm, 0.001));
		Late->SetNumberField(TEXT("predictedCm"), McpFindings::Round(Run.LateExpectedCm, 0.001));
		Late->SetNumberField(TEXT("othersComparedBefore"), Run.OthersComparedBefore);
		Out->SetObjectField(TEXT("lateInput"), Late);
	}
	return Out;
}
} // namespace McpLagComp
