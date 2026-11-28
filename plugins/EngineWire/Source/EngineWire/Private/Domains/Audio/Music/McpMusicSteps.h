// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicScore.h"

class UAudioComponent;
class UMetaSoundSource;
class USoundWave;
class UWorld;

// The steps of the music actions: the score read from a request, the plan and proof as replies, the proof itself.
namespace McpMusicSteps
{
inline const FName StateParameter(TEXT("State"));

USoundWave* LoadWave(const FString& Path);

// The quantum: "beat", "bar" (default) or "phrase" (phraseBars bars).
bool ReadQuantum(const TSharedPtr<FJsonObject>& Payload, McpMusicScore::FScore& Score, FString& OutError);

// stems (Sound Wave paths, the order of each state's gains), states [{name, gains}], initialState (name or index).
bool ReadScore(const TSharedPtr<FJsonObject>& Payload, bool bStates, McpMusicScore::FScore& Score, double& OutBpm, FString& OutError, FString& OutCode);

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

#if MCP_HAS_MUSIC_GRAPH
// The model check of the graph read back, then the render with scripted requests and its audit.
bool Prove(UMetaSoundSource& Sound, const McpMusicScore::FScore& Score, FPlayed& Out, FString& OutError);

/** The proof as a reply: the model check and the render's audit. */
TSharedPtr<FJsonObject> ProofJson(const FPlayed& Played);

/** The audio component of the actor that plays the score. */
UAudioComponent* FindMusic(UWorld* World, const FString& ActorName);
#endif
} // namespace McpMusicSteps
