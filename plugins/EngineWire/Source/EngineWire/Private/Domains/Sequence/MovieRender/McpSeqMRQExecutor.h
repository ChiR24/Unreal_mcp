#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "Dom/JsonObject.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

class UMoviePipelineExecutorBase;
class UMoviePipelineQueue;

namespace McpSequenceMovieRender {
struct FRenderWaitState;

TSubclassOf<UMoviePipelineExecutorBase> ResolveExecutorClass(
    const TSharedPtr<FJsonObject> &Payload, FString &OutMessage,
    FString &OutCode);
// The executor set up for Queue: the level open now when asked, and a Play In Editor render of a never-saved map allowed
// only then (MRQ_MAP_UNSAVED otherwise).
bool PrepareExecutor(UMoviePipelineExecutorBase *Executor,
                     UMoviePipelineQueue *Queue, bool bUseCurrentLevel,
                     FString &OutMessage, FString &OutCode);
void AttachOutputCapture(UMoviePipelineExecutorBase *Executor,
                         TSharedRef<FRenderWaitState> State);
}

#endif
