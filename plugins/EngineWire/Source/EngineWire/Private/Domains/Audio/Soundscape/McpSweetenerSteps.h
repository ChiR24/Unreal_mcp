// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Audio/Soundscape/McpSweeteners.h"

class AAmbientSound;
class UMetaSoundSource;
class UWorld;

// The steps of the sweetener actions: the spec read from a request, the emitters placed for it, the proof.
namespace McpSweetenerSteps
{
FName SceneTag(const FString& Prefix);

/** sounds (Sound Wave paths), weights, noRepeats, ratePerMinute, and the tick: tickSeconds, or bpm and subdivision
 *  (the beat's subdivision, so events land on the music's grid). Without sounds (an audit), Spec keeps none. */
bool ReadSpec(const TSharedPtr<FJsonObject>& Payload, bool bSounds, McpSweeteners::FSpec& Spec, FString& OutError, FString& OutCode);

/** The one-shots the graph read back holds, loaded and decoded, for an audit given no sounds. */
bool SoundsFromGraph(const McpSweeteners::FWritten& Written, McpSweeteners::FSpec& Spec, FString& OutError, FString& OutCode);

struct FEmitter
{
    AAmbientSound* Actor = nullptr;
    int32 Seed = -1;
};

/** The Ambient Sounds tagged for this prefix and the Seed each one's component sets. */
TArray<FEmitter> Emitters(UWorld* World, const FString& Prefix);

struct FProof
{
    McpMusicCheck::FChecked Graph;
    TArray<McpSweeteners::FHeard> Heard;
    McpMusicCheck::FChecked Statistics;
    McpMusicCheck::FChecked Emitters;
    int32 Failed = 0;
    int32 Block = 0;
};

#if MCP_HAS_SWEETENERS
/** The graph read back against the spec, the render at each emitter's seed (at most four) against its replay, the
 *  hour-long replays' statistics, and the emitters' seeds. */
bool Prove(UMetaSoundSource& Sound, McpSweeteners::FSpec& Spec, const McpSweeteners::FWritten& Written, const TArray<FEmitter>& Placed, double AuditSeconds, double Hours, FProof& Out,
           FString& OutError);
#endif

TSharedPtr<FJsonObject> ProofJson(const FProof& Proof);
} // namespace McpSweetenerSteps
