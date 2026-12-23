// Copyright (c) 2025 EngineWire Contributors
//
// test_corrections' verdict, from what McpLagCompCorrections.cpp counted (see McpLagComp.h).

#include "LagComp/McpLagComp.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpLagComp
{
TSharedPtr<FJsonObject> VerifyCorrections(const FCorrections& Run)
{
	TArray<TSharedPtr<FJsonValue>> Problems, Notes, Tracks;
	// A correction reaches the client a round trip after the move it corrects, plus the server's wait between
	// adjustments (NetworkMinTimeBetweenClientAdjustments, 0.1 s) and a frame or two either side.
	const double Bound = (Run.LatencyMs + Run.JitterMs) / 1000.0 + 0.35;
	TArray<FString> Steady, Uncorrected, Slow, Diverged, Unmatched, Unrewindable, Unsettled, Hitched, Unsteady;
	int32 Corrections = 0;
	for (const FCorrectionTrack& Track : Run.Tracks)
	{
		const FString At = FString::Printf(TEXT("%s in %s"), *Track.Actor, *Track.Client);
		Corrections += Track.Quiet + Track.After + Track.Hitched + Track.Late;
		if (Track.Hitched > 0)
		{
			Hitched.Add(FString::Printf(TEXT("%s: %d"), *At, Track.Hitched));
		}
		if (Track.FinalCm < 0.0 && !Track.bRemote)
		{
			Unmatched.Add(At);
			continue;
		}
		const double Window = (Track.QuietUntilS >= 0.0 ? Track.QuietUntilS : Run.QuietSeconds) - Track.QuietFromS;
		if (Track.bAutonomous && Run.bDriven && !Track.bRemote && Track.SteadyAtS < 0.0)
		{
			Unsteady.Add(At);
		}
		if (Track.bAutonomous && Window > 0.0 && Track.Quiet / Window > Run.MaxQuietPerSecond)
		{
			Steady.Add(FString::Printf(TEXT("%s: %d in %.1f s"), *At, Track.Quiet, Window));
		}
		if (Track.bDisturbed && Track.bAutonomous && Run.bDisturbApplied && Track.After == 0)
		{
			Uncorrected.Add(At);
		}
		if (Track.bDisturbed && Track.FirstAfterS > Bound)
		{
			Slow.Add(FString::Printf(TEXT("%s: %.2f s"), *At, Track.FirstAfterS));
		}
		// Seen from the server only: the client has settled once the server stops correcting it.
		const double Left = Run.Seconds - Run.DisturbAt - Run.SettleSeconds;
		if (Track.bRemote && Track.bDisturbed && Run.bDisturbApplied && Track.LastAfterS > FMath::Max(Left, Bound))
		{
			Unsettled.Add(FString::Printf(TEXT("%s: corrected %.2f s after"), *At, Track.LastAfterS));
		}
		if (Track.FinalCm > Run.ToleranceCm)
		{
			Diverged.Add(FString::Printf(TEXT("%s: %.1f cm"), *At, Track.FinalCm));
		}
		// A shown actor that moved, whose view no rewind of the server's history reproduces: hits checked with lag
		// compensation still miss what the shooter saw (the client extrapolates or smooths past the server's path).
		if (Track.ViewErrorRewoundCm > Run.ToleranceCm && Track.ViewTravelCm > 10.0 * Run.ToleranceCm)
		{
			Unrewindable.Add(FString::Printf(TEXT("%s: %.1f cm at a %.0f ms rewind"), *At, Track.ViewErrorRewoundCm, Track.ViewDelayMs));
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("actor"), Track.Actor);
		Row->SetStringField(TEXT("client"), Track.Client);
		Row->SetStringField(TEXT("role"), Track.bAutonomous ? TEXT("autonomous") : TEXT("simulated"));
		Row->SetBoolField(TEXT("disturbed"), Track.bDisturbed);
		Row->SetNumberField(TEXT("correctionsWarmup"), Track.Warmup);
		Row->SetNumberField(TEXT("correctionsQuiet"), Track.Quiet);
		Row->SetNumberField(TEXT("correctionsAfter"), Track.After);
		Row->SetNumberField(TEXT("correctionsHitched"), Track.Hitched);
		Row->SetNumberField(TEXT("correctionsLate"), Track.Late);
		Row->SetNumberField(TEXT("steadyFromS"), McpFindings::Round(Track.QuietFromS, 0.001));
		Row->SetNumberField(TEXT("maxCorrectionCm"), McpFindings::Round(Track.MaxCm, 0.01));
		Row->SetNumberField(TEXT("firstCorrectionAfterS"), McpFindings::Round(Track.FirstAfterS, 0.001));
		Row->SetNumberField(TEXT("lastCorrectionAfterS"), McpFindings::Round(Track.LastAfterS, 0.001));
		Row->SetBoolField(TEXT("remote"), Track.bRemote);
		if (!Track.bRemote)
		{
			Row->SetNumberField(TEXT("maxDivergenceCm"), McpFindings::Round(Track.MaxDivergenceCm, 0.01));
			Row->SetNumberField(TEXT("finalDivergenceCm"), McpFindings::Round(Track.FinalCm, 0.01));
		}
		if (Track.ViewDelayMs >= 0.0)
		{
			Row->SetNumberField(TEXT("viewDelayMs"), McpFindings::Round(Track.ViewDelayMs, 0.1));
			Row->SetNumberField(TEXT("viewErrorNowCm"), McpFindings::Round(Track.ViewErrorNowCm, 0.01));
			Row->SetNumberField(TEXT("viewErrorRewoundCm"), McpFindings::Round(Track.ViewErrorRewoundCm, 0.01));
			Row->SetNumberField(TEXT("viewTravelCm"), McpFindings::Round(Track.ViewTravelCm, 0.01));
		}
		Tracks.Add(MakeShared<FJsonValueObject>(Row));
	}
	McpFindings::Finding(Problems, TEXT("steady_corrections"), Steady.Num(), FString::Printf(TEXT("The server corrected a client's own pawn more than %.1f times a second with nothing disturbing it: the client predicts its movement differently from the server under this lag."), Run.MaxQuietPerSecond), Steady);
	McpFindings::Finding(Problems, TEXT("disturbance_uncorrected"), Uncorrected.Num(), TEXT("The server changed a client's pawn and that client was never corrected: it trusts the client's position, so a server-side hit, knockback or teleport is lost."), Uncorrected);
	McpFindings::Finding(Problems, TEXT("slow_correction"), Slow.Num(), FString::Printf(TEXT("The first correction after the disturbance came later than the round trip allows (%.2f s)."), Bound), Slow);
	McpFindings::Finding(Problems, TEXT("diverged"), Diverged.Num(), FString::Printf(TEXT("After the last steps without input, a client's copy is still more than %.1f cm from the server's: the client never converges."), Run.ToleranceCm), Diverged);
	McpFindings::Finding(Problems, TEXT("not_settled"), Unsettled.Num(), TEXT("A client in another process was still being corrected in the last settle seconds after the disturbance: it does not settle on the server's state."), Unsettled);
	McpFindings::Finding(Problems, TEXT("view_not_rewindable"), Unrewindable.Num(), FString::Printf(TEXT("What a client shows of an actor it does not control matches no rewind of the server's history within %.1f cm: a lag-compensated hit check still misses what the shooter saw."), Run.ToleranceCm), Unrewindable);
	McpFindings::Finding(Notes, TEXT("unmatched"), Unmatched.Num(), TEXT("No copy of these actors in that client (not replicated to it, or not relevant there)."), Unmatched);
	McpFindings::Finding(Notes, TEXT("not_disturbed"), Run.Disturbed.IsEmpty() ? 1 : 0, TEXT("Nothing was disturbed: only steady-state corrections are tested. Name an actor in disturb to test a server-side change."));
	McpFindings::Finding(Notes, TEXT("not_steady"), Unsteady.Num(), TEXT("A driven pawn never reached its full speed before quietSeconds, so its steady state was not judged: give it more quietSeconds."), Unsteady);
	McpFindings::Finding(Notes, TEXT("frame_hitch"), Hitched.Num(), TEXT("Corrections of a client's own pawn that each followed a frame longer than the server's MaxMoveDeltaTime, by about the distance that frame loses: the client moves such a frame for MaxMoveDeltaTime and the server for longer, so these come from the frame rate, not the prediction, and are not counted as steady corrections."), Hitched);
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetNumberField(TEXT("clients"), Run.Clients);
	Out->SetNumberField(TEXT("remoteClients"), Run.RemoteClients);
	Out->SetNumberField(TEXT("latencyMs"), Run.LatencyMs);
	Out->SetNumberField(TEXT("jitterMs"), Run.JitterMs);
	Out->SetNumberField(TEXT("lossPercent"), Run.LossPercent);
	Out->SetBoolField(TEXT("driven"), Run.bDriven);
	Out->SetBoolField(TEXT("disturbApplied"), Run.bDisturbApplied);
	Out->SetStringField(TEXT("disturbed"), Run.Disturbed);
	Out->SetNumberField(TEXT("corrections"), Corrections);
	Out->SetNumberField(TEXT("serverErrors"), Run.ServerErrors);
	Out->SetArrayField(TEXT("tracks"), Tracks);
	if (Run.bLeftOut)
	{
		Out->SetStringField(TEXT("leftOut"), McpHandlerUtils::LeftOutMessage);
	}
	return Out;
}
} // namespace McpLagComp
