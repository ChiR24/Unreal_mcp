// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Audio/McpMetaSoundRender.h"
#include "Domains/Audio/Soundscape/McpSweeteners.h"
#include "UObject/StrongObjectPtr.h"

class AAmbientSound;
class ULevel;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UMetaSoundSource;
class USoundWave;
class UWorld;

// The steps of the sweetener actions: the spec read from a request, the emitters placed for it, the proof.
namespace McpSweetenerSteps
{
FName SceneTag(const FString& Prefix);

/** play_sweeteners' clock (the payload's clockName) as the audio renderer last reported it: a start queued just before the
 *  call (play_adaptive_music's) is applied on the renderer's next buffers, and the clock reads stopped until then. True
 *  when that clock exists and reads stopped: Again then runs in the request's brackets once it reads running, or once
 *  ClockSettleSeconds have passed, so the call reads everything again and refuses only a clock still stopped. */
constexpr double ClockSettleSeconds = 0.5;
bool AwaitClock(UEngineWireSubsystem* Self, const FString& RequestId, UWorld& World, const TSharedPtr<FJsonObject>& Payload, TFunction<void(UEngineWireSubsystem&)> Again);

/** The owner a compile of Prefix in World writes into its MetaSound (McpAudioOutputs): a rerun of that prefix in that
 *  map rewrites it, and an asset at assetPath made by hand or by another owner is refused (ASSET_EXISTS). */
FString OutputOwner(const UWorld& World, const FString& Prefix);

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
    McpSweeteners::FRules Statistics;
    McpMusicCheck::FChecked Emitters;
    int32 Failed = 0;       // rules missed
    int32 Inconclusive = 0; // rules not measured (nothing to read them from): not missed, and no pass while any is
    int32 Block = 0;
};

#if MCP_HAS_SWEETENERS
// A proof under way: what its renders are, in the order they come back.
struct FProving
{
    FProof Proof;
    TArray<int32> Probed; // the one-shots the first renders decode as played, by index in the spec's sounds
    TArray<int32> Seeds;  // the seeds proven, the emitters' own; the first four are rendered after the probes
    int32 Frames = 0;
};

/** The emitters' rules into Proof.Emitters: each of Placed plays Sound and sets a Seed, and the seeds are distinct (and,
 *  given Proved, the very seeds the proof rendered and replayed). The distinct seeds, in the order they are found. */
TArray<int32> CheckEmitters(const UMetaSoundSource& Sound, const TArray<FEmitter>& Placed, FProof& Proof, const TArray<int32>* Proved = nullptr);

/** The graph read back against the spec, checked now; OutJobs are the proof's renders (McpMetaSoundRender): each
 *  one-shot not yet decoded through a probe of its Wave Player, then Sound at each of Seeds (at most four; the graph's
 *  own Seed when none is given). False with OutError, and OutCode PATH_NOT_PERMITTED (left as it was otherwise), when a
 *  one-shot the graph plays is outside a path-restricted caller's paths: nothing is rendered then. */
bool BeginProve(UMetaSoundSource& Sound, McpSweeteners::FSpec& Spec, const McpSweeteners::FWritten& Written, const TArray<int32>& Seeds, double AuditSeconds, FProving& Proving,
                TArray<McpMetaSoundRender::FJob>& OutJobs, FString& OutError, FString& OutCode);

/** Once the renders are in: the one-shots taken as played, each seed's render against its replay, and the hour-long
 *  replays' statistics. False with OutError, naming the render and the frames it made, when a render holds fewer frames
 *  than asked (none is padded with silence). Reads only what it is given (no object, no world), so it runs off the game
 *  thread. */
bool EndProve(McpSweeteners::FSpec& Spec, const McpSweeteners::FWritten& Written, double Hours, FProving& Proving, TArray<McpMetaSoundRender::FRendered>&& Rendered,
              FString& OutError);

/** The rules Proof missed, counted into Proof.Failed, and those it did not measure, into Proof.Inconclusive. */
void Tally(FProof& Proof);

/** What a compile writes and places once its proof has rendered on a probe. */
struct FPlan
{
    TWeakObjectPtr<UWorld> World;     // the level the emitters go to: another one open by then refuses the step
    TWeakObjectPtr<ULevel> Level;     // its current level when the call came: the emitters are spawned in it, and another
                                      // one current by then (or it unloaded) refuses the step
    FString AssetPath;                // the MetaSound's package path
    FString Prefix;
    TArray<FVector> At;               // where the emitters stand
    TArray<int32> Seeds;              // the Seed each sets, in the order of At (the seeds proven)
    int32 SeedDefault = 0;            // the graph's own Seed
    double Radius = 400.0, Falloff = 3000.0, Volume = 1.0;
    McpMetaSoundRender::FRates Rates; // what the probe rendered at: the asset must render at them too
    FString Untouched;                // what a refusal before the write says of the asset and the level
};

/** Whether a compile may rewrite Existing, the MetaSound at its assetPath, for the emitters of Prefix, once its owner
 *  is checked (OutputOwner): refused with ASSET_EXISTS when it is not a sweetener graph (or holds a Seed input of another type)
 *  or anything but those emitters uses it (naming the users). Asked when the call comes and again before the write. */
bool CheckExisting(UWorld& World, UMetaSoundSource& Existing, const FString& Prefix, FString& OutError, FString& OutCode);

/** The compile's last step, in its request's brackets once the proof is in: the spec's graph written into the asset
 *  (refused when the asset no longer renders at the probe's rates), read back and checked into Proof.Graph; the new
 *  emitters placed, the asset saved, and only then the emitters an earlier compile placed removed; the emitters checked
 *  into Proof.Emitters. Resp gets emitters, removed, notRemoved and the step's undo. Null with OutError and OutCode when
 *  it stops: the new emitters are destroyed and the asset put back from its state before the write, whatever undo holds
 *  (a created asset deleted), and OutError says what that left, so a refused compile leaves the asset, its file and the
 *  level's emitters as they were. */
UMetaSoundSource* WriteAndPlace(UWorld& World, const FPlan& Plan, const McpSweeteners::FSpec& Spec, FProof& Proof, const TSharedPtr<FJsonObject>& Resp, FString& OutError,
                                FString& OutCode);

/** A one-shot a compile writes into its asset, held from the call to its last step (the probe that names it is let go
 *  once the renders end): the write names it only as the very wave proven. */
struct FHeldWave
{
    TStrongObjectPtr<USoundWave> Wave;
    FString Path;
    FGuid Data; // its compressed data's id once the renders ended (Proven): a reimport, or an edit to how it plays, changes it
};

/** Spec's one-shots, held now. */
TArray<FHeldWave> HoldWaves(const McpSweeteners::FSpec& Spec);

/** Each one's data read as the renders end. */
void Proven(TArray<FHeldWave>& Waves);

/** Whether each is still the wave proven, asked before the write names them: false with OutError and OutCode for one
 *  deleted since (ASSET_NOT_FOUND), or reloaded, replaced, reimported or changed in how it plays (RENDER_FAILED). */
bool SameWaves(const TArray<FHeldWave>& Waves, FString& OutError, FString& OutCode);

/** audit_sweeteners: Sound and the emitters Placed proven from the core ticker; the call answers once the proof is in, in
 *  its brackets, with Resp. */
void AuditLater(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, UMetaSoundSource& Sound, McpSweeteners::FSpec&& Spec,
                const McpSweeteners::FWritten& Written, const TArray<FEmitter>& Placed, double AuditSeconds, double Hours, const TSharedPtr<FJsonObject>& Resp);

/** compile_sweeteners: the spec's graph, written into Probe (a probe made with the asset's rates, read back as Written),
 *  proven at Plan's seeds from the core ticker; once the proof is in, the compile's last step (WriteAndPlace) and the
 *  answer, in its brackets. Nothing is written or placed before the proof has rendered: one that cannot render leaves
 *  the asset and the level as they were. Probe is let go once its renders end. */
void CompileLater(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, UMetaSoundSource& Probe, McpSweeteners::FSpec&& Spec,
                  const McpSweeteners::FWritten& Written, FPlan&& Plan, double AuditSeconds, double Hours, const TSharedPtr<FJsonObject>& Resp);

/** What the proof says as a whole: fail when a rule is missed, inconclusive when none is but one is not measured,
 *  pass otherwise. */
const TCHAR* Verdict(const FProof& Proof);

/** The proof as the reply gives it: pass (no rule missed or unmeasured), verdict, rulesMissed, inconclusive, and each
 *  group's rules, a rule not measured flagged inconclusive. */
TSharedPtr<FJsonObject> ProofJson(const FProof& Proof);
#endif
} // namespace McpSweetenerSteps
