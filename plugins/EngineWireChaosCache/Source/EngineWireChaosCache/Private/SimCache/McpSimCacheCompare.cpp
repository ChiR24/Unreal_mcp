// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compare_sim_cache and verify_sim_cache. Two recordings of the same simulation are set side by side
// particle by particle: each key of either is matched with the other at the same time, and how far apart they are,
// when the first one leaves the tolerance and which particle strays most is the regression answer.

#include "SimCache/McpSimCache.h"

#include "EngineWireSubsystem.h"

#if MCP_HAS_SIM_CACHE
#include "Chaos/CacheCollection.h"
#include "Chaos/ChaosCache.h"
#include "Components/PrimitiveComponent.h"
#include "Editor.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpSimCache
{
FDiff Compare(const FCache& Baseline, const FCache& Candidate, double ToleranceCm)
{
	FDiff Out;
	Out.DurationDelta = Candidate.Duration - Baseline.Duration;
	// The keys are compared over the time both recorded; a recording that stops early (or runs on) by more than one
	// frame step has a stretch the other never had, which no key comparison can call a match.
	const double Step = FMath::Max(FMath::Max(Baseline.MedianStep, Candidate.MedianStep),
		FMath::Max(Baseline.Frames > 1 ? Baseline.Duration / (Baseline.Frames - 1) : 0.0, Candidate.Frames > 1 ? Candidate.Duration / (Candidate.Frames - 1) : 0.0));
	Out.bDurationGap = FMath::Abs(Out.DurationDelta) > Step + 1.0e-4;
	// A transform track and a channel series can share a particle index: each is matched with its own kind.
	const auto KeyOf = [](const FSeries& Series) { return (static_cast<int64>(Series.Particle) << 1) | (Series.bChannel ? 1 : 0); };
	TMap<int64, const FSeries*> Theirs;
	for (const FSeries& Series : Candidate.Series)
	{
		Theirs.Add(KeyOf(Series), &Series);
	}
	TSet<int64> Seen;
	double SumSquares = 0.0;
	int64 Samples = 0;
	const double End = FMath::Min(Baseline.Duration, Candidate.Duration) + 1.0e-4;
	for (const FSeries& Mine : Baseline.Series)
	{
		Seen.Add(KeyOf(Mine));
		const FSeries* const* Other = Theirs.Find(KeyOf(Mine));
		if (!Other)
		{
			Out.Missing.Add(Mine.Particle);
			continue;
		}
		++Out.Compared;
		bool bOver = false;
		// Both sides' keys: the engine keeps only the ends of a run of equal transforms, so a candidate that moves
		// between two baseline keys while the baseline rests shows only at the candidate's own keys.
		const auto Sample = [&](const FSeries& Keyed, const FSeries& Other)
		{
			for (int32 Key = 0; Key < Keyed.Times.Num() && Keyed.Times[Key] <= End; ++Key)
			{
				const double Time = Keyed.Times[Key];
				const double Error = FVector::Dist(Keyed.Positions[Key], Other.At(Time));
				SumSquares += Error * Error;
				++Samples;
				if (Error > Out.MaxError)
				{
					Out.MaxError = Error;
					Out.WorstParticle = Mine.Particle;
					Out.WorstAt = Time;
				}
				if (Error > ToleranceCm)
				{
					bOver = true;
					Out.DivergedAt = Out.DivergedAt < 0.0 ? Time : FMath::Min(Out.DivergedAt, Time);
				}
			}
		};
		Sample(Mine, **Other);
		Sample(**Other, Mine);
		Out.OverTolerance += bOver ? 1 : 0;
	}
	for (const FSeries& Series : Candidate.Series)
	{
		if (!Seen.Contains(KeyOf(Series)))
		{
			Out.Extra.Add(Series.Particle);
		}
	}
	Out.RmsError = Samples ? FMath::Sqrt(SumSquares / Samples) : 0.0;
	return Out;
}

void AddComparison(FJsonObject& Out, const TArray<FCache>& Baseline, const TArray<FCache>& Candidate, double ToleranceCm)
{
	using McpFindings::Round;
	TArray<TSharedPtr<FJsonValue>> Rows, OnlyBaseline, OnlyCandidate;
	bool bMatches = true;
	double Worst = 0.0;
	for (const FCache& Mine : Baseline)
	{
		const FCache* Other = Candidate.FindByPredicate([&Mine](const FCache& Each) { return Each.Name == Mine.Name; });
		if (!Other)
		{
			OnlyBaseline.Add(MakeShared<FJsonValueString>(Mine.Name));
			bMatches = false;
			continue;
		}
		const FDiff Diff = Compare(Mine, *Other, ToleranceCm);
		const bool bSame = Diff.OverTolerance == 0 && Diff.Missing.IsEmpty() && Diff.Extra.IsEmpty() && Diff.Compared > 0 && !Diff.bDurationGap;
		bMatches &= bSame;
		Worst = FMath::Max(Worst, Diff.MaxError);
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("cache"), Mine.Name);
		Row->SetStringField(TEXT("verdict"), bSame ? TEXT("matches") : TEXT("differs"));
		Row->SetNumberField(TEXT("particles"), Diff.Compared);
		Row->SetNumberField(TEXT("maxErrorCm"), McpFindings::Round(Diff.MaxError, 0.001));
		Row->SetNumberField(TEXT("rmsErrorCm"), McpFindings::Round(Diff.RmsError, 0.001));
		Row->SetNumberField(TEXT("worstParticle"), Diff.WorstParticle);
		Row->SetNumberField(TEXT("worstAtSeconds"), McpFindings::Round(Diff.WorstAt, 0.001));
		Row->SetNumberField(TEXT("divergedAtSeconds"), Diff.DivergedAt < 0.0 ? -1.0 : McpFindings::Round(Diff.DivergedAt, 0.001));
		Row->SetNumberField(TEXT("particlesOverTolerance"), Diff.OverTolerance);
		Row->SetNumberField(TEXT("missingParticles"), Diff.Missing.Num());
		Row->SetNumberField(TEXT("extraParticles"), Diff.Extra.Num());
		Row->SetNumberField(TEXT("durationDeltaSeconds"), McpFindings::Round(Diff.DurationDelta, 0.001));
		Row->SetBoolField(TEXT("durationGap"), Diff.bDurationGap);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	for (const FCache& Theirs : Candidate)
	{
		if (!Baseline.ContainsByPredicate([&Theirs](const FCache& Each) { return Each.Name == Theirs.Name; }))
		{
			OnlyCandidate.Add(MakeShared<FJsonValueString>(Theirs.Name));
			bMatches = false;
		}
	}
	Out.SetStringField(TEXT("verdict"), bMatches && Rows.Num() ? TEXT("matches") : TEXT("differs"));
	Out.SetNumberField(TEXT("toleranceCm"), ToleranceCm);
	Out.SetNumberField(TEXT("maxErrorCm"), McpFindings::Round(Worst, 0.001));
	Out.SetArrayField(TEXT("comparison"), Rows);
	Out.SetArrayField(TEXT("onlyInBaseline"), OnlyBaseline);
	Out.SetArrayField(TEXT("onlyInCandidate"), OnlyCandidate);
}

bool HandleVerifySimCache(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Path = GetJsonStringField(Payload, TEXT("collectionPath"));
	UChaosCacheCollection* Collection = LoadCollection(Path);
	if (!Collection)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is not a Chaos cache collection."), *Path), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	const FString Only = GetJsonStringField(Payload, TEXT("cacheName"));
	const TArray<FCache> Caches = ReadAll(*Collection, Only);
	if (!Only.IsEmpty() && Caches.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No cache '%s' in %s."), *Only, *Collection->GetPathName()), TEXT("NOT_FOUND"));
		return true;
	}
	const TSharedPtr<FJsonObject> Result = Verify(Collection->GetPathName(), Caches, FMath::Max(GetJsonNumberField(Payload, TEXT("maxSpeedCmS"), 10000.0), 1.0));
	// With actorName, whether the engine would play each cache back on that actor's component.
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	if (!ActorName.IsEmpty())
	{
		UWorld* World = GEditor ? (McpHandlerUtils::IsPlaySessionRunning() ? McpHandlerUtils::GetPlayWorld() : McpHandlerUtils::GetEditorWorld()) : nullptr;
		AActor* Actor = World ? FindActorByNameInWorldForMcp(World, ActorName, false) : nullptr;
		if (!Actor)
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor '%s' in the level."), *ActorName), TEXT("NOT_FOUND"));
			return true;
		}
		TArray<FString> Refused;
		TArray<UPrimitiveComponent*> Components;
		Actor->GetComponents(Components);
		// Any of the actor's cacheable components may be the one a cache plays on: judged against each, not the first.
		const auto PlaysOnActor = [&Components](UChaosCache& Cache)
		{
			return Components.ContainsByPredicate([&Cache](UPrimitiveComponent* Each) { return Each && Cacheable(*Each) && PlaysOn(*Each, Cache).Get(false); });
		};
		for (UChaosCache* Cache : Collection->GetCaches())
		{
			if (Cache && (Only.IsEmpty() || Cache->GetName() == Only) && !PlaysOnActor(*Cache))
			{
				Refused.Add(Cache->GetName());
			}
		}
		TArray<TSharedPtr<FJsonValue>> Problems = Result->GetArrayField(TEXT("problems"));
		McpFindings::Finding(Problems, TEXT("incompatible"), Refused.Num(), FString::Printf(TEXT("Caches the engine will not play back on %s (its particles do not match, or it has no cacheable component)."), *ActorName), Refused);
		Result->SetArrayField(TEXT("problems"), Problems);
		Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d caches; %s."), *Collection->GetPathName(), Caches.Num(), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleCompareSimCache(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString BasePath = GetJsonStringField(Payload, TEXT("baselinePath"));
	const FString CandidatePath = GetJsonStringField(Payload, TEXT("candidatePath"));
	UChaosCacheCollection* Base = LoadCollection(BasePath);
	UChaosCacheCollection* Candidate = LoadCollection(CandidatePath);
	if (!Base || !Candidate)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is not a Chaos cache collection."), Base ? *CandidatePath : *BasePath), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	const FString Only = GetJsonStringField(Payload, TEXT("cacheName"));
	const double Tolerance = FMath::Max(GetJsonNumberField(Payload, TEXT("toleranceCm"), 1.0), 0.0);
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("baseline"), Base->GetPathName());
	Result->SetStringField(TEXT("candidate"), Candidate->GetPathName());
	AddComparison(*Result, ReadAll(*Base, Only), ReadAll(*Candidate, Only), Tolerance);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s against %s: largest gap %.3f cm (tolerance %.3f cm); %s."), *Candidate->GetName(), *Base->GetName(),
		Result->GetNumberField(TEXT("maxErrorCm")), Tolerance, *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpSimCache
#else
namespace McpSimCache
{
static bool NotBuilt(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's ChaosCaching plugin lacks the API EngineWire's Chaos cache bridge is written against (caches that record channels, a cache manager that evaluates on demand), so nothing of it was linked: use a newer engine."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}
bool HandleVerifySimCache(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return NotBuilt(Bridge, RequestId, Socket); }
bool HandleCompareSimCache(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return NotBuilt(Bridge, RequestId, Socket); }
bool HandleRecordSimCache(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return NotBuilt(Bridge, RequestId, Socket); }
} // namespace McpSimCache
#endif
