// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Audio/McpMetaSoundRender.h"
#include "Domains/Audio/Soundscape/McpSweeteners.h"

class AAmbientSound;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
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
// A proof under way: what its renders are, in the order they come back.
struct FProving
{
    FProof Proof;
    TArray<int32> Probed; // the one-shots the first renders decode as played, by index in the spec's sounds
    TArray<int32> Seeds;  // the emitters' distinct seeds; the first four are rendered after the probes
    int32 Frames = 0;
};

/** The graph read back against the spec and the emitters' seeds, checked now; OutJobs are the proof's renders
 *  (McpMetaSoundRender): each one-shot not yet decoded through a probe of its Wave Player, then Sound at each emitter's
 *  seed (at most four). False with OutError, and OutCode PATH_NOT_PERMITTED (left as it was otherwise), when a one-shot
 *  the graph plays is outside a path-restricted caller's paths: nothing is rendered then. */
bool BeginProve(UMetaSoundSource& Sound, McpSweeteners::FSpec& Spec, const McpSweeteners::FWritten& Written, const TArray<FEmitter>& Placed, double AuditSeconds, FProving& Proving,
                TArray<McpMetaSoundRender::FJob>& OutJobs, FString& OutError, FString& OutCode);

/** Once the renders are in: the one-shots taken as played, each seed's render against its replay, and the hour-long
 *  replays' statistics. Reads only what it is given (no object, no world), so it runs off the game thread. */
void EndProve(McpSweeteners::FSpec& Spec, const McpSweeteners::FWritten& Written, double Hours, FProving& Proving, TArray<McpMetaSoundRender::FRendered>&& Rendered);

/** compile_sweeteners (bCompile, its asset saved and emitters placed) or audit_sweeteners: the proof rendered from the
 *  core ticker and the call answered once it is in, in its brackets, with Resp. */
void ProveLater(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, bool bCompile, UMetaSoundSource& Sound,
                McpSweeteners::FSpec&& Spec, const McpSweeteners::FWritten& Written, const TArray<FEmitter>& Placed, double AuditSeconds, double Hours, const TSharedPtr<FJsonObject>& Resp);
#endif

TSharedPtr<FJsonObject> ProofJson(const FProof& Proof);
} // namespace McpSweetenerSteps
