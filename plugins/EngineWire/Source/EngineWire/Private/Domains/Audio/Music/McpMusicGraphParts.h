// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Audio/Music/McpMusicGraph.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Domains/Audio/McpMetaSoundWriter.h"

// What writing the score's MetaSound and its probe sources share: the interface's pin names, the source made looping
// stereo, a stem's Wave Player, the graph registered.
namespace McpMusicGraph
{
inline const FName OnPlay(TEXT("UE.Source.OnPlay"));
inline const FName LeftOut(TEXT("UE.OutputFormat.Stereo.Audio:0"));
inline const FName RightOut(TEXT("UE.OutputFormat.Stereo.Audio:1"));
inline const FName StateInput(TEXT("State"));

// The source made a looping stereo one: the output format becomes stereo and the one-shot interface (On Finished)
// goes.
bool MakeLoopingStereo(FMetaSoundFrontendDocumentBuilder& Builder, TScriptInterface<IMetaSoundDocumentInterface>& Document, UMetaSoundSource& Sound, FString& OutError);

// A stem's looping stereo Wave Player, started by On Play on its first downbeat and looping its whole bars. Times
// sit half a frame in, so the reader's truncation lands on the frame meant.
FGuid AddStemPlayer(FMcpMetaSoundWriter& W, const McpMusicScore::FStem& Stem, double SR, const FVector2D& At, const FGuid& PlayId, FName PlayPin);

/** The source conformed to its document and registered with the frontend, so it renders what was written. */
void Register(UMetaSoundSource& Sound);
} // namespace McpMusicGraph
#endif
