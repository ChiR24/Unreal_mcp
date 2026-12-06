// Copyright (c) 2025 EngineWire Contributors
//
// The input delivery check's findings: the project's delivery and each actor's that overrides it (McpLagCompDelivery.cpp).

#include "LagComp/McpLagComp.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpLagComp
{
TSharedPtr<FJsonObject> CheckDelivery(const FFacts& Facts, TArray<TSharedPtr<FJsonValue>>& Problems)
{
	TArray<FString> Holes, Pasts, Persists, Unproven;
	bool bHole = false, bPast = false, bPersists = false, bUnproven = false;
	const TSharedPtr<FJsonObject> Out = CheckDeliveryAt(Facts, Facts.Delivery, bHole, bPast, bPersists, bUnproven);
	const auto Note = [&](const FString& Where)
	{
		if (bHole) { Holes.Add(Where); }
		if (bPast) { Pasts.Add(Where); }
		if (bPersists) { Persists.Add(Where); }
		if (bUnproven) { Unproven.Add(Where); }
	};
	Note(TEXT("the project's settings"));
	TArray<TSharedPtr<FJsonValue>> Actors;
	for (const FDelivery& Each : Facts.ActorDeliveries)
	{
		Actors.Add(MakeShared<FJsonValueObject>(CheckDeliveryAt(Facts, Each, bHole, bPast, bPersists, bUnproven)));
		Note(Each.Actor);
	}
	if (!Actors.IsEmpty())
	{
		Out->SetArrayField(TEXT("actors"), Actors);
	}
	const FString Network = FString::Printf(TEXT("a %.0f ms round trip, %.0f ms of jitter and up to %d packets lost in a row"), Facts.TargetLatencyMs, Facts.JitterMs, FMath::Max(0, Facts.LossBurst));
	McpFindings::Finding(Problems, TEXT("input_hole"), Holes.Num(),
		FString::Printf(TEXT("Under %s, a player's input can miss the server's tick once the network has been quiet (the fewest inputs per packet and the smallest buffer the engine scales down to): the server guesses it, so the player is corrected and resimulates. holeSchedule is the shortest such delivery; the engine then sends more inputs and lengthens the buffer (ceiling says whether that is enough). Raise np2.Resim.DynamicInputReplicationScaling.MinInputs and np2.Resim.DynamicInputBufferScaling.MinBufferTime (np2.Resim.RedundantInputs and np2.TickOffsetBufferTime where scaling is off)."), *Network), Holes);
	McpFindings::Finding(Problems, TEXT("input_hole_persists"), Persists.Num(),
		FString::Printf(TEXT("Under %s, inputs still miss the server's tick with the inputs per packet and the buffer scaled to their caps (or with scaling off): players keep being corrected for as long as the network stays this bad. ceiling.holeSchedule is the shortest such delivery. Raise np2.Resim.DynamicInputReplicationScaling.MaxInputsPercent or np2.Resim.DynamicInputBufferScaling.MaxBufferTime."), *Network), Persists);
	McpFindings::Finding(Problems, TEXT("rewind_past_history"), Pasts.Num(),
		FString::Printf(TEXT("Under %s, the server's correction for a guessed input can reach the client further back than its %d frames of physics history (the client leads by the input buffer as well as the delay): it cannot rewind to it and snaps. pastHistorySchedule is the shortest such delivery. Raise MaxSupportedLatencyPrediction."),
			*Network, HistoryFrames(Facts)), Pasts);
	McpFindings::Finding(Problems, TEXT("input_check_incomplete"), Unproven.Num(),
		FString::Printf(TEXT("Under %s, the input delivery check could not cover every delivery (inputDelivery.unproven says why), so no hole found there is not proof that none exists."), *Network), Unproven);
	return Out;
}
} // namespace McpLagComp
