// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "AudioParameter.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMetaSound.h"
#include "Domains/Audio/McpMetaSoundRender.h"
#include "Domains/Audio/Music/McpMusicCheck.h"

class UMetaSoundSource;

// The adaptive score as a looping stereo MetaSound source (no one-shot interface): an Int32 graph input State, a
// Trigger Repeat clock started on On Play at the quantum, and per stem a looping stereo Wave Player (started on the
// downbeat, looping its whole bars), an Array Get that reads the stem's gain for State from its gain table on each
// clock tick only (so a change of State waits for the quantum), an InterpTo that crossfades to it, and a Multiply per
// channel into the stereo outputs. Written with the document builder (5.5+); read back node by node and edge by edge
// for the model check; played offline through the engine's own MetaSound generator with State set block by block
// (McpMetaSoundRender, from the core ticker).
namespace McpMusicGraph
{
#if MCP_HAS_GRAPH_IR_METASOUND
#define MCP_HAS_MUSIC_GRAPH 1
bool Write(UMetaSoundSource& Sound, const McpMusicScore::FScore& Score, FString& OutError);

bool ReadBack(UMetaSoundSource& Sound, McpMusicCheck::FWritten& Out, FString& OutError);

/** The block size the source runs at for this rate. */
int32 BlockFrames(const UMetaSoundSource& Sound, double SampleRate);

/** The render of Frames of the source from its first block, stereo, with each request's state set before its block runs
 *  (McpMetaSoundRender); Parameters are the instance's defaults (as an audio component's), set before its graph is built. */
McpMetaSoundRender::FJob Job(UMetaSoundSource& Sound, double SampleRate, int32 Frames, const TArray<McpMusicCheck::FRequest>& Requests,
                             const TArray<FAudioParameter>& Parameters = TArray<FAudioParameter>());

/** The stem as the score's Wave Player plays it, for Frames from the first block: OutJob renders the stem alone through a
 *  Wave Player set as the plan sets it (start, loop) in a transient probe source, by the engine's generator (a perceptual
 *  codec drops what masking hides and a loop seam reseeks the decoder, so the imported PCM is not what plays). The job
 *  holds the probe, let go as its render ends (bDiscard). */
bool StemProbe(const McpMusicScore::FStem& Stem, int32 Frames, McpMetaSoundRender::FJob& OutJob, FString& OutError);

/** The probe's render taken as the stem: Left and Right then hold Frames of it by output frame (bAsPlayed). */
void TakeAsPlayed(McpMusicScore::FStem& Stem, McpMetaSoundRender::FRendered&& Rendered, int32 Frames);
#else
#define MCP_HAS_MUSIC_GRAPH 0
#endif
} // namespace McpMusicGraph
