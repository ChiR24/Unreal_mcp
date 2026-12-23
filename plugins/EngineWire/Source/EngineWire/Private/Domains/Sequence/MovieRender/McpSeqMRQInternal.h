#pragma once

#include "Core/Compatibility/McpMoviePipelineCompat.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQ.h"
#include "Foundation/McpScopedEditorTransaction.h"

class UMoviePipelineExecutorJob;
class UMoviePipelineMasterConfig;
class UMoviePipelinePrimaryConfig;
class UMoviePipelineQueue;
class UMoviePipelineQueueSubsystem;
class UMoviePipelineOutputSetting;
class UMoviePipelineSetting;
class UMovieGraphConfig;
class UMovieGraphNode;

#include "String/LexFromString.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace McpSequenceMovieRender {
// The UserData prefix that marks a render job this plugin made, before its id.
inline const TCHAR *const RenderJobIdPrefix = TEXT("mcp.renderJobId=");

// Payload.settings.<Name> as an int.
inline bool TryGetSettingsInt(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Name, int32 &Out) {
  const TSharedPtr<FJsonObject> *Settings = nullptr;
  return Payload.IsValid() && Payload->TryGetObjectField(TEXT("settings"), Settings) &&
         Settings && Settings->IsValid() && (*Settings)->TryGetNumberField(Name, Out);
}

// "WIDTHxHEIGHT" with two positive integers.
inline bool TryParseResolution(const FString &Text, FIntPoint &Out) {
  FString Left, Right;
  if (!Text.Split(TEXT("x"), &Left, &Right) && !Text.Split(TEXT("X"), &Left, &Right))
    return false;
  return LexTryParseString(Out.X, *Left) && LexTryParseString(Out.Y, *Right) && Out.X > 0 && Out.Y > 0;
}

// The id after RenderJobIdPrefix in a job's UserData; empty for a job this plugin did not make.
FString GetJobId(UMoviePipelineExecutorJob *Job);
// renderGraph (McpSeqMRQGraph.cpp): the job's settings compiled into a Movie Render Graph asset of its own
// (/Game/EngineWire/RenderGraphs/MRG_<job id>) that the job then renders from; refused by name for a setting the graph
// has no node for (MRQ_GRAPH_UNSUPPORTED_SETTING), or on an engine whose graph lacks what it compiles to
// (MRQ_GRAPH_UNAVAILABLE). IsCompiledGraphJob: the job renders from such a graph, so each queue or start recompiles it.
bool CompileRenderGraph(UMoviePipelineExecutorJob *Job, FString &OutMessage, FString &OutCode);
bool IsCompiledGraphJob(UMoviePipelineExecutorJob *Job);
FString CompiledGraphPath(UMoviePipelineExecutorJob *Job);
// The graph CompileRenderGraph saved for a job that is then refused and taken out again (create_render_job), deleted
// so no asset outlives the job: true when none is left, else OutLeft names it.
bool DeleteCompiledGraph(UMoviePipelineExecutorJob *Job, FString &OutLeft);
// The queue is one for the whole editor. A caller held to paths reaches only the jobs that render its own content: the
// sequence, and the map the render's Play copies, both inside its paths (McpSeqMRQReach.cpp). Another caller's job is
// as if absent to it: never resolved, counted, removed, toggled or rendered, and never weighed by its queue limits.
// Any other caller reaches every job.
bool JobInReach(const UMoviePipelineExecutorJob *Job);
TArray<UMoviePipelineExecutorJob *> JobsInReach(UMoviePipelineQueue *Queue);
// For a held caller's render: every enabled job out of its reach is put down for this render, its earlier flag added to
// OutPrevious for the render's teardown (RestoreJobEnabledStates) to put back. Nothing for any other caller.
void HoldRenderToReach(
    UMoviePipelineQueue *Queue,
    TArray<TPair<TWeakObjectPtr<UMoviePipelineExecutorJob>, bool>> &OutPrevious);

bool LoadRequiredModule(const TCHAR *ModuleName, FString &OutMessage,
                        FString &OutCode);
UMoviePipelineQueueSubsystem *GetQueueSubsystem(FString &OutMessage,
                                                FString &OutCode);
// The queue subsystem for a request that changes which jobs the queue holds or has enabled. Null, the refusal sent
// (MRQ_ALREADY_RENDERING), while a render runs: it goes from job to job of the live queue, so a job added or enabled
// then would join that render, whoever's it is, and the end of the render would undo the change.
UMoviePipelineQueueSubsystem *ResolveIdleQueueSubsystem(
    UEngineWireSubsystem *Subsystem, const FString &RequestId,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
UMoviePipelineExecutorJob *ResolveJob(const TSharedPtr<FJsonObject> &Payload,
                                      UMoviePipelineQueue *Queue,
                                      FString &OutMessage, FString &OutCode);
MCP_MOVIE_PIPELINE_CONFIG_CLASS *ResolveConfig(
    UMoviePipelineExecutorJob *Job, FString &OutMessage, FString &OutCode);
UMoviePipelineOutputSetting *ApplyOutputSettings(
    UMoviePipelineExecutorJob *Job, const TSharedPtr<FJsonObject> &Payload,
    FString &OutMessage, FString &OutCode);
bool ValidateOutputSettingsPayload(const TSharedPtr<FJsonObject> &Payload,
                                   FString &OutMessage, FString &OutCode);
bool ValidateRenderOutputDirectory(const FString &OutputDirectory,
                                   FString &OutResolvedDirectory,
                                   FString &OutValidationError);
bool ValidateFileNameFormat(const FString &FileNameFormat,
                            FString &OutValidationError);
bool ValidateRenderJobName(const FString &JobName,
                           FString &OutValidationError);
bool ValidateJobForExecution(UMoviePipelineExecutorJob *Job,
                             bool bUseCurrentLevel, FString &OutMessage,
                             FString &OutCode);
void EnsureEssentialSettings(UMoviePipelineExecutorJob *Job);
// outputFormat (png, jpg, bmp, exr or video) swaps the job's frame or video output; a job that encodes a video
// always numbers its frames.
bool ApplyOutputFormat(MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config, UMoviePipelineOutputSetting *Output,
                       const TSharedPtr<FJsonObject> &Payload, FString &OutMessage, FString &OutCode);
// The class names of the job's enabled frame and video outputs (and its command-line encoder).
TArray<TSharedPtr<FJsonValue>> DescribeOutputFormats(const MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config);
TSharedPtr<FJsonObject> BuildJobResult(UMoviePipelineExecutorJob *Job,
                                       UMoviePipelineQueue *Queue);
void SendError(UEngineWireSubsystem *Subsystem, const FString &RequestId,
               TSharedPtr<FMcpBridgeWebSocket> Socket, const FString &Message,
               const FString &Code);
// The queue subsystem's queue and the payload's job; sends the refusal and returns null on a miss.
UMoviePipelineExecutorJob *ResolveRequestJob(UEngineWireSubsystem *Subsystem,
                                             const FString &RequestId,
                                             TSharedPtr<FMcpBridgeWebSocket> Socket,
                                             const TSharedPtr<FJsonObject> &Payload,
                                             UMoviePipelineQueue *&OutQueue);

bool HandleCreateRenderJob(UEngineWireSubsystem *Subsystem,
                           const FString &RequestId,
                           const TSharedPtr<FJsonObject> &Payload,
                           TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRemoveRenderJob(UEngineWireSubsystem *Subsystem,
                           const FString &RequestId,
                           const TSharedPtr<FJsonObject> &Payload,
                           TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureRenderCamera(UEngineWireSubsystem *Subsystem,
                                 const FString &RequestId,
                                 const TSharedPtr<FJsonObject> &Payload,
                                 TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCancelRender(UEngineWireSubsystem *Subsystem,
                        const FString &RequestId,
                        const TSharedPtr<FJsonObject> &Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureOutputSettings(UEngineWireSubsystem *Subsystem,
                                   const FString &RequestId,
                                   const TSharedPtr<FJsonObject> &Payload,
                                   TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAddRenderPass(UEngineWireSubsystem *Subsystem,
                         const FString &RequestId,
                         const TSharedPtr<FJsonObject> &Payload,
                         TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureAntiAliasing(UEngineWireSubsystem *Subsystem,
                                 const FString &RequestId,
                                 const TSharedPtr<FJsonObject> &Payload,
                                 TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureConsoleVariables(UEngineWireSubsystem *Subsystem,
                                     const FString &RequestId,
                                     const TSharedPtr<FJsonObject> &Payload,
                                     TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureBurnIns(UEngineWireSubsystem *Subsystem,
                            const FString &RequestId,
                            const TSharedPtr<FJsonObject> &Payload,
                            TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleQueueRender(UEngineWireSubsystem *Subsystem,
                       const FString &RequestId,
                       const TSharedPtr<FJsonObject> &Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleStartRender(UEngineWireSubsystem *Subsystem,
                       const FString &RequestId,
                       const TSharedPtr<FJsonObject> &Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket);

#if MCP_HAS_MOVIE_RENDER_GRAPH
// McpSeqMRQGraphParts.cpp: the parts CompileRenderGraph (McpSeqMRQGraph.cpp) builds a job's graph from.
namespace GraphParts {
// /Game/EngineWire/RenderGraphs/MRG_<job id>.
FString GraphPackageOf(UMoviePipelineExecutorJob *Job);
// The graph's frame output node class for a job frame output, or null when the graph has none for it.
UClass *GraphFrameOutputClass(const UMoviePipelineSetting *Setting);
// The job's file name format in the graph's tokens.
FString GraphFileNameFormat(FString Format);
// Chains Nodes into the output node's pin Pin, upstream first, by their unnamed pins; OutFailed names an edge refused.
bool Chain(UMovieGraphConfig &Graph, const TArray<UMovieGraphNode *> &Nodes, const FName &Pin, FString &OutFailed);
// Clears the node's property Name and turns its override Override on, where the node has them.
void ClearUnused(UMovieGraphNode &Node, const TCHAR *Name, const TCHAR *Override);
// A graph for PackagePath built in the transient package, with its one branch GraphBranch.
UMovieGraphConfig *NewGraph(const FString &PackagePath, const TCHAR *GraphBranch);
// Graph put in its package and saved there, the earlier compile's graph moved out of the way and dropped only once the
// save succeeded; false (Graph dropped, the earlier graph back in its package, the job still on it) otherwise.
bool InstallGraph(UMovieGraphConfig &Graph, const FString &PackagePath);
} // namespace GraphParts
#endif
}
