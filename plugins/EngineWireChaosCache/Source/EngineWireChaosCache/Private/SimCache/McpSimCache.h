// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class AChaosCacheManager;
class UChaosCache;
class UChaosCacheCollection;
class UEngineWireSubsystem;
class UPrimitiveComponent;

// Chaos simulation caches (animation_physics verify_sim_cache, record_sim_cache, compare_sim_cache). Every Chaos
// simulation the engine can cache (geometry collections, simulating meshes, cloth, flesh, grooms) records into the same
// UChaosCache: per-particle transform tracks, or per-particle channels (cloth and flesh keep PositionX/Y/Z there). A
// cache is read here as one position series per particle, which is what the checks and the regression compare use.
namespace McpSimCache
{
struct FSeries
{
	int32 Particle = INDEX_NONE;
	bool bChannel = false;  // read from the channel curves, not a transform track: the same index can hold both
	TArray<float> Times;
	TArray<FVector> Positions;  // cache space, cm

	FVector At(double Time) const;  // linear between keys, held at the ends
};

struct FCache
{
	FString Name;
	FString Component;  // the recorded component's class
	double Duration = 0.0;
	int32 Frames = 0;
	int32 TransformTracks = 0;
	int32 ChannelParticles = 0;
	TArray<FString> Channels;
	int64 Keys = 0;
	TArray<FSeries> Series;
	int32 NonFinite = 0;
	int32 NonFiniteParticle = INDEX_NONE;
	double MedianStep = 0.0;  // seconds between keys
	double LongestStep = 0.0;
	double LongestStepAt = 0.0;
	double TopSpeed = 0.0;  // cm/s between two keys
	int32 TopSpeedParticle = INDEX_NONE;
	double TopSpeedAt = 0.0;
	int32 Still = 0;  // series that never move more than a millimetre
};

struct FDiff
{
	int32 Compared = 0;
	TArray<int32> Missing;  // particles in the baseline only
	TArray<int32> Extra;    // in the candidate only
	double MaxError = 0.0;  // cm
	double RmsError = 0.0;
	int32 WorstParticle = INDEX_NONE;
	double WorstAt = 0.0;
	double DivergedAt = -1.0;  // first time any particle is further apart than the tolerance; -1 when none is
	int32 OverTolerance = 0;   // particles that ever are
	double DurationDelta = 0.0;
	bool bDurationGap = false; // the two end more than a frame step apart: the part only one recorded is not compared
};

FCache Read(const UChaosCache& Cache);
void ReadChannels(const UChaosCache& Cache, FCache& Out);  // the channel series, keys and channel names
FDiff Compare(const FCache& Baseline, const FCache& Candidate, double ToleranceCm);

/** The adapter's verdict on playing Cache back on Component; unset when no adapter takes the component's class. */
TOptional<bool> PlaysOn(UPrimitiveComponent& Component, UChaosCache& Cache);
/** True when an engine cache adapter records Component's class. */
bool Cacheable(const UPrimitiveComponent& Component);

/** verify_sim_cache's answer for a collection's caches: verdict, problems, notes and one row per cache. */
TSharedPtr<FJsonObject> Verify(const FString& Collection, const TArray<FCache>& Caches, double MaxSpeedCmS);
/** compare_sim_cache's rows: one per cache name in both, and the names in only one. Adds verdict matches | differs. */
void AddComparison(FJsonObject& Out, const TArray<FCache>& Baseline, const TArray<FCache>& Candidate, double ToleranceCm);

UChaosCacheCollection* LoadCollection(const FString& Path);
TArray<FCache> ReadAll(const UChaosCacheCollection& Collection, const FString& Only = FString());

// A cache manager driven alike on every engine: a component observed for recording under Name, and the recording
// started and stopped (stopping closes the caches, which writes their pending frames).
void Observe(AChaosCacheManager& Manager, UPrimitiveComponent& Component, FName Name);
void StartRecording(AChaosCacheManager& Manager);
void StopRecording(AChaosCacheManager& Manager);

bool HandleVerifySimCache(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompareSimCache(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRecordSimCache(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpSimCache
