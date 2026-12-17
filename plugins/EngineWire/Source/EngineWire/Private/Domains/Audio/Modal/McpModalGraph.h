// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS
#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMetaSound.h"
#include "Domains/Audio/McpMetaSoundRender.h"
#include "Domains/Audio/Modal/McpModalSynth.h"

class UMetaSoundSource;

// The modal bank as a MetaSound source: On Play fires an AD envelope (the contact pulse, a triangle of the contact
// time) into one Biquad Filter band pass per mode, each scaled by its gain and all summed to the mono output; On
// Finished fires once the slowest mode is 60 dB down. Written with the document builder the engine holds for the
// asset (5.5+), so the MetaSound editor shows it as made by hand; then played offline through the engine's own
// MetaSound generator, the very graph a play would run (McpMetaSoundRender, from the core ticker).
namespace McpModalGraph
{
#if MCP_HAS_GRAPH_IR_METASOUND
#define MCP_HAS_MODAL_GRAPH 1
/** Replaces every node but the interface's with the bank. */
bool Write(UMetaSoundSource& Sound, const McpModalSynth::FBank& Bank, FString& OutError);

/** The render of Seconds of the MetaSound from its first sound, mono, through UMetaSoundSource::CreateSoundGenerator. */
McpMetaSoundRender::FJob Job(UMetaSoundSource& Sound, double SampleRate, double Seconds);
#else
#define MCP_HAS_MODAL_GRAPH 0
#endif
} // namespace McpModalGraph

#else
#define MCP_HAS_MODAL_GRAPH 0
#endif
