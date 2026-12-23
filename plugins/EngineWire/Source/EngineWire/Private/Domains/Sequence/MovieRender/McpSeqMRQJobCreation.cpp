#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Dom/JsonValue.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "Domains/Sequence/MovieRender/McpSeqMRQCompletion.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQResourceLimits.h"

#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "LevelSequence.h"
#include "EngineWireSubsystem.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "MoviePipelineEditorBlueprintLibrary.h"
#include "MoviePipelineQueue.h"
#include "MoviePipelineQueueSubsystem.h"

namespace McpSequenceMovieRender {
UMoviePipelineQueueSubsystem *ResolveIdleQueueSubsystem(
    UEngineWireSubsystem *Subsystem, const FString &RequestId,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Message, Code;
  UMoviePipelineQueueSubsystem *QueueSubsystem = GetQueueSubsystem(Message, Code);
  if (QueueSubsystem && (QueueSubsystem->GetActiveExecutor() || QueueSubsystem->IsRendering())) {
    QueueSubsystem = nullptr;
    Message = TEXT("The queue cannot change while a render runs; ask again once it finishes.");
    Code = TEXT("MRQ_ALREADY_RENDERING");
  }
  if (!QueueSubsystem)
    SendError(Subsystem, RequestId, Socket, Message, Code);
  return QueueSubsystem;
}

bool HandleCreateRenderJob(UEngineWireSubsystem *Subsystem,
                           const FString &RequestId,
                           const TSharedPtr<FJsonObject> &Payload,
                           TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Message, Code;
  UMoviePipelineQueueSubsystem *QueueSubsystem =
      ResolveIdleQueueSubsystem(Subsystem, RequestId, Socket);
  if (!QueueSubsystem)
    return true;
  const FString SequencePath =
      McpGetFirstStringField(Payload, {TEXT("sequencePath")});
  ULevelSequence *Sequence =
      Cast<ULevelSequence>(McpLoadAsset(SequencePath));
  if (!Sequence)
    return SendError(Subsystem, RequestId, Socket,
                     FString::Printf(TEXT("create_render_job requires a valid sequencePath: %s does not load as a "
                                          "Level Sequence."), *SequencePath),
                     TEXT("INVALID_SEQUENCE")),
           true;

  UMoviePipelineQueue *Queue = QueueSubsystem->GetQueue();
  if (!Queue)
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("Movie Render Queue is unavailable."),
                     TEXT("MRQ_QUEUE_UNAVAILABLE")),
           true;
  if (!ValidateQueueResourceLimits(Queue, Message, Code))
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  FSoftObjectPath MapObjectPath;
  const FString MapPath = McpGetFirstStringField(Payload, {TEXT("mapPath")});
  if (!MapPath.IsEmpty()) {
    UWorld *MapAsset =
        Cast<UWorld>(McpLoadAsset(MapPath));
    if (!MapAsset)
      return SendError(Subsystem, RequestId, Socket,
                       FString::Printf(TEXT("Map is not a valid UWorld: %s"),
                                       *MapPath),
                       TEXT("INVALID_MAP")),
             true;
    MapObjectPath = FSoftObjectPath(MapAsset);
  }
  const FString JobName =
      McpGetFirstStringField(Payload, {TEXT("renderJobName"), TEXT("jobName")});
  if (!JobName.IsEmpty() && !ValidateRenderJobName(JobName, Message))
    return SendError(Subsystem, RequestId, Socket, Message,
                     TEXT("INVALID_RENDER_JOB_NAME")),
           true;
  if (!ValidateOutputSettingsPayload(Payload, Message, Code))
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;

  const bool bWasDirty = MCP_GET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue);
  UMoviePipelineExecutorJob *Job =
      UMoviePipelineEditorBlueprintLibrary::CreateJobFromSequence(Queue,
                                                                  Sequence);
  if (!Job)
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("Failed to allocate Movie Render Queue job."),
                     TEXT("MRQ_JOB_CREATE_FAILED")),
           true;
  // The id first: the graph a roll back deletes is named by it, and a job without one names an asset that is not its own.
  Job->UserData = FString::Printf(TEXT("%s%s"), RenderJobIdPrefix,
                                  *FGuid::NewGuid().ToString());
  // The job taken out again, and the render graph it compiled with it: a refusal leaves no asset behind.
  const auto RollBackJob = [Queue, Job, bWasDirty, &Message]() {
    Queue->DeleteJob(Job);
    MCP_SET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue, bWasDirty);
    FString Left;
    if (!DeleteCompiledGraph(Job, Left))
      Message += FString::Printf(TEXT(" The render graph %s it compiled could not be deleted: delete it with manage_asset delete."), *Left);
  };
  UMoviePipelineEditorBlueprintLibrary::EnsureJobHasDefaultSettings(Job);
  if (!JobName.IsEmpty())
    Job->JobName = JobName;
  if (MapObjectPath.IsValid())
    Job->Map = MapObjectPath;
  // Without mapPath the engine gives the job the level open in the editor (or a map the sequence is used in), whoever's
  // it is: a caller held to paths may make only a job of its own content, which it alone then reaches.
  if (!JobInReach(Job)) {
    RollBackJob();
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("Nothing was made: the map this render job would render lies outside the paths this caller "
                          "is held to. Name a map inside them with mapPath."),
                     TEXT("PATH_NOT_PERMITTED")),
           true;
  }
  EnsureEssentialSettings(Job);
  Message.Reset();
  if (!ApplyOutputSettings(Job, Payload, Message, Code)) {
    RollBackJob();
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  }
  // A note when the start frame had to move off the sequence's first frame: said in the receipt, as configure does.
  const FString Note = Message;
  // The limits read the job's own settings, not its graph: judged before the graph is compiled and saved, so a job
  // over them leaves no graph to take back.
  if (!ValidateQueueResourceLimits(Queue, Message, Code)) {
    RollBackJob();
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  }
  if (GetJsonBoolField(Payload, TEXT("renderGraph"), false) && !CompileRenderGraph(Job, Message, Code)) {
    RollBackJob();
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  }
  MCP_SET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue, true);
  Subsystem->SendAutomationResponse(Socket, RequestId, true,
                                    Note.IsEmpty() ? FString(TEXT("Movie Render Queue job created."))
                                                   : TEXT("Movie Render Queue job created; ") + Note,
                                    BuildJobResult(Job, Queue));
  return true;
}

// Takes one job (jobId or renderJobName) or every job (allJobs) out of the queue; rendered files stay on disk.
bool HandleRemoveRenderJob(UEngineWireSubsystem *Subsystem,
                           const FString &RequestId,
                           const TSharedPtr<FJsonObject> &Payload,
                           TSharedPtr<FMcpBridgeWebSocket> Socket) {
  UMoviePipelineQueueSubsystem *QueueSubsystem = ResolveIdleQueueSubsystem(Subsystem, RequestId, Socket);
  if (!QueueSubsystem)
    return true;
  UMoviePipelineQueue *Queue = QueueSubsystem->GetQueue();
  int32 Removed = 0;
  TArray<FString> Graphs; // a renderGraph job's compiled graph goes with it
  const auto NoteGraph = [&Graphs](UMoviePipelineExecutorJob *Job) {
    if (IsCompiledGraphJob(Job))
      Graphs.Add(CompiledGraphPath(Job));
  };
  if (Queue && GetJsonBoolField(Payload, TEXT("allJobs"), false)) {
    // Every job this caller reaches: a caller held to paths empties only its own part of the queue.
    for (UMoviePipelineExecutorJob *Job : JobsInReach(Queue)) {
      NoteGraph(Job);
      Queue->DeleteJob(Job);
      ++Removed;
    }
  } else {
    UMoviePipelineExecutorJob *Job = ResolveRequestJob(Subsystem, RequestId, Socket, Payload, Queue);
    if (!Job)
      return true;
    NoteGraph(Job);
    Queue->DeleteJob(Job);
    Removed = 1;
  }
  TArray<FString> Deleted, Kept;
  for (const FString &Graph : Graphs)
    (McpSafeOperations::McpDeleteAssetAndFile(Graph) ? Deleted : Kept).Add(Graph);
  MCP_SET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue, true);
  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetNumberField(TEXT("removedCount"), Removed);
  if (!Deleted.IsEmpty())
    Result->SetArrayField(TEXT("deletedRenderGraphs"), McpHandlerUtils::ToJsonStringArray(Deleted));
  Result->SetNumberField(TEXT("queueJobCount"), JobsInReach(Queue).Num());
  // The jobs are out of the queue either way; a graph still there is named, as no job is left to remove it through.
  if (!Kept.IsEmpty()) {
    Result->SetArrayField(TEXT("notDeletedRenderGraphs"), McpHandlerUtils::ToJsonStringArray(Kept));
    Subsystem->SendAutomationResponse(
        Socket, RequestId, false,
        FString::Printf(TEXT("Removed %d job(s) from the Movie Render Queue, but their render graph(s) %s could not be deleted "
                             "(notDeletedRenderGraphs): delete them with manage_asset delete."),
                        Removed, *FString::Join(Kept, TEXT(", "))),
        Result, TEXT("DELETE_FAILED"));
    return true;
  }
  Subsystem->SendAutomationResponse(
      Socket, RequestId, true,
      FString::Printf(TEXT("Removed %d job(s) from the Movie Render Queue."), Removed), Result);
  return true;
}

// The queue window's Stop: the executor cancels every job, and MRQ puts back the sequence state it held for the render.
bool HandleCancelRender(UEngineWireSubsystem *Subsystem,
                        const FString &RequestId,
                        const TSharedPtr<FJsonObject> &Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Message, Code;
  UMoviePipelineQueueSubsystem *QueueSubsystem = GetQueueSubsystem(Message, Code);
  if (!QueueSubsystem)
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  UMoviePipelineExecutorBase *Executor = QueueSubsystem->GetActiveExecutor();
  // A caller held to paths stops only a render its own start_render began, and is answered alike whether another
  // caller's render runs or none does, so it learns nothing of a render that is not its own.
  const FMcpCapabilityPrincipal *Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
  const bool bHeld = Caller && Caller->IsPathRestricted();
  if (!Executor || !Executor->IsRendering() || !MayStopRender(Caller, Executor))
    return SendError(Subsystem, RequestId, Socket,
                     bHeld ? TEXT("No Movie Render Queue render this caller started is running; nothing was stopped.")
                           : TEXT("No Movie Render Queue render is running."),
                     TEXT("MRQ_NOT_RENDERING")),
           true;
  Executor->CancelAllJobs();
  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetBoolField(TEXT("cancelRequested"), true);
  Subsystem->SendAutomationResponse(
      Socket, RequestId, true,
      TEXT("The render was told to stop; frames already written stay on disk. A start_render call still open answers "
           "once it has stopped."),
      Result);
  return true;
}
}

#endif
