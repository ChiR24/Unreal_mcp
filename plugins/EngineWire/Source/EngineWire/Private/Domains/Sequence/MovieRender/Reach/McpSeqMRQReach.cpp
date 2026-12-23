// Copyright (c) 2025 EngineWire Contributors
//
// The Movie Render Queue's jobs as the active request's caller may reach them (McpSeqMRQInternal.h): the queue is one
// for the whole editor, so a caller held to paths is given only the jobs that render its own content.
#include "Core/Compatibility/McpMoviePipelineCompat.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"

#include "Foundation/McpCapabilityPrincipal.h"
#include "MoviePipelineQueue.h"

namespace McpSequenceMovieRender {
bool JobInReach(const UMoviePipelineExecutorJob *Job) {
  if (!Job)
    return false;
  if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    return true;
  // The sequence plays and the map is the world the render's Play copies: both are content, and a job either one of
  // lies outside the paths renders what another team made.
  const FString Sequence = Job->Sequence.GetLongPackageName();
  const FString Map = Job->Map.GetLongPackageName();
  return !Sequence.IsEmpty() && McpCapabilityPrincipal::ActiveRequestPermitsPath(Sequence) &&
         !Map.IsEmpty() && McpCapabilityPrincipal::ActiveRequestPermitsPath(Map);
}

TArray<UMoviePipelineExecutorJob *> JobsInReach(UMoviePipelineQueue *Queue) {
  TArray<UMoviePipelineExecutorJob *> Jobs;
  if (!Queue)
    return Jobs;
  for (UMoviePipelineExecutorJob *Job : Queue->GetJobs()) {
    if (JobInReach(Job))
      Jobs.Add(Job);
  }
  return Jobs;
}

void HoldRenderToReach(
    UMoviePipelineQueue *Queue,
    TArray<TPair<TWeakObjectPtr<UMoviePipelineExecutorJob>, bool>> &OutPrevious) {
  if (!Queue || !McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    return;
  for (UMoviePipelineExecutorJob *Job : Queue->GetJobs()) {
    if (!Job || JobInReach(Job) || !Job->IsEnabled())
      continue;
    OutPrevious.Emplace(Job, true);
    Job->SetIsEnabled(false);
  }
}
} // namespace McpSequenceMovieRender

#endif
