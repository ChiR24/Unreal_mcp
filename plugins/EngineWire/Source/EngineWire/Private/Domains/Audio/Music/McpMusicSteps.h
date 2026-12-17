// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicScore.h"

class FMcpBridgeWebSocket;
class UAudioComponent;
class UEngineWireSubsystem;
class UMetaSoundSource;
class USoundWave;
class UWorld;

// The steps of the music actions: the score read from a request, the plan and proof as replies, the proof itself.
namespace McpMusicSteps
{
inline const FName StateParameter(TEXT("State"));

/** A stem or one-shot read for analysis: the Sound Wave at Path decoded into Out. Null-safe refusals: ASSET_NOT_FOUND, or
 *  PATH_NOT_PERMITTED when the wave it resolves to (a redirector can lead elsewhere) is outside a path-restricted caller's
 *  paths. The decoded sounds of one request are held at once (a left and a right float a frame), so HeldFrames counts
 *  them: past 2^27 frames in all (about 46 minutes at 48 kHz) the wave is refused before it is decoded. */
bool ReadStem(const FString& Path, double& HeldFrames, McpMusicScore::FStem& Out, FString& OutError, FString& OutCode);

// The quantum: "beat", "bar" (default) or "phrase" (phraseBars bars).
bool ReadQuantum(const TSharedPtr<FJsonObject>& Payload, McpMusicScore::FScore& Score, FString& OutError);

// stems (Sound Wave paths, the order of each state's gains), states [{name, gains}], initialState (name or index).
bool ReadScore(const TSharedPtr<FJsonObject>& Payload, bool bStates, McpMusicScore::FScore& Score, double& OutBpm, FString& OutError, FString& OutCode);

/** The request's state held to the states Written (a score read back) holds (McpMusicCheck::StateCount): a whole number
 *  from 0 below their count, else false with OutError (INVALID_ARGUMENT), before anything is set. */
bool ReadState(const TSharedPtr<FJsonObject>& Payload, const McpMusicCheck::FWritten& Written, int32& OutState, FString& OutError);

TArray<TSharedPtr<FJsonValue>> RulesJson(const TArray<McpMusicCheck::FRule>& Rules);

/** Value rounded to a multiple of Step, for replies. */
double Round(double Value, double Step);

/** The score as planned: tempo, stems, states and quantum. */
TSharedPtr<FJsonObject> PlanJson(const McpMusicScore::FScore& Score);

struct FPlayed
{
    McpMusicCheck::FChecked Model;
    McpMusicCheck::FAudit Audit;
    int32 Block = 0;
    double Seconds = 0.0;
};

/** The rules a proof missed, for its message: "(N rules missed)", with the advisory rules missed and the inconclusive
 *  ones after when there are any. */
FString MissedText(const FPlayed& Played);

/** The proof's verdict over the model check and the render: fail, inconclusive or pass (McpMusicCheck::Verdict). */
const TCHAR* ProofVerdict(const FPlayed& Played);

#if MCP_HAS_MUSIC_GRAPH
// A proof under way: the score, and the requests its render scripts.
struct FProving
{
    McpMusicScore::FScore Score;
    TArray<McpMusicCheck::FRequest> Requests;
    int32 Block = 0;
    int32 Frames = 0;
    McpMetaSoundRender::FRates Rates; // what the score played at: EndProve's asset must render at them too
};

// The proof's renders (McpMetaSoundRender), the score's first: Sound with requests of every state off the quantum, then
// each stem alone through a probe of its Wave Player. Refused at once when Sound's graph cannot be read back. The
// stems' imported PCM is let go once the renders are made: the audit reads them as played.
bool BeginProve(UMetaSoundSource& Sound, FProving& Proving, TArray<McpMetaSoundRender::FJob>& OutJobs, FString& OutError);

// Once the renders are in: the model check of Asset's graph read back and the render's audit. The stems are taken as
// their Wave Players played them (bAsPlayed), as the sweeteners' proof does: no copy of the PCM is held. Refused when
// Asset no longer renders at the rates the score played at (its settings changed while it played).
bool EndProve(UMetaSoundSource& Asset, FProving& Proving, TArray<McpMetaSoundRender::FRendered>&& Rendered, FPlayed& Out, FString& OutError);

/** The proof as a reply: the model check and the render's audit. */
TSharedPtr<FJsonObject> ProofJson(const FPlayed& Played);

/** compile_adaptive_music (bCompile) or audit_adaptive_music once the score is planned (Resp holds the plan): the proof's
 *  renders run from the core ticker and the call answers once they are in, in its brackets. A compile proves the score
 *  written into a probe with the asset's rates, then writes the asset, checks the model on the asset read back, keeps
 *  its timing (KeepTiming) and saves it, in its last step: a proof that cannot run leaves the asset as it was. */
void ProveLater(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, bool bCompile, const FString& AssetPath,
                const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Resp, McpMusicScore::FScore&& Score);

/** The timing Score was compiled with (its meter, tempo and quantum, and the request's quantum and phrase), kept in the
 *  asset's package metadata for play_adaptive_music. */
void KeepTiming(UMetaSoundSource& Sound, const TSharedPtr<FJsonObject>& Payload, const McpMusicScore::FScore& Score);

/** The meter and quantum to play Sound on: the timing it was compiled with (KeepTiming); a request's beatsPerBar,
 *  quantum or phraseBars that would change it, or a clock (PeriodS, read back) that no longer ticks its quantum, is
 *  refused with OutError. A score with no kept timing (made by hand, or before it was kept) plays on the request's
 *  (4 beats a bar, bar quanta, by default). */
bool PlayTiming(const UMetaSoundSource& Sound, const TSharedPtr<FJsonObject>& Payload, double PeriodS, McpMusicScore::FScore& Score, FString& OutError);

/** The audio component of Host that plays an adaptive score: a MetaSound source whose graph reads back (into
 *  OutWritten) with an Int32 State input; null when none of its audio components plays one. */
UAudioComponent* FindMusic(AActor& Host, McpMusicCheck::FWritten& OutWritten);
#endif
} // namespace McpMusicSteps
