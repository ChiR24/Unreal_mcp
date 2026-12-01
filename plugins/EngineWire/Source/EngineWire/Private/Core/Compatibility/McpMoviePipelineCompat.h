#pragma once

// Movie Render Pipeline's config header and queue dirty flag, by engine version. Only the movie render files include
// this: the config header is on the include path only of a module that depends on MovieRenderPipelineCore.
#include "Core/Compatibility/McpVersionCompatibility.h"

// These macros are only defined when Movie Render Pipeline is actually enabled
// (MCP_HAS_MOVIE_RENDER_PIPELINE=1). When MRP is disabled, callers gate the
// related #include with the same flag, so the macros being undefined is safe.
// When MRP is enabled, the standard MRP config header must be present so the
// macros resolve to a real include path; otherwise we #error with a clear
// message instead of letting the broken #include produce a confusing error.
#if MCP_HAS_MOVIE_RENDER_PIPELINE
#if __has_include("MoviePipelinePrimaryConfig.h")
#define MCP_MOVIE_PIPELINE_CONFIG_HEADER "MoviePipelinePrimaryConfig.h"
#define MCP_MOVIE_PIPELINE_CONFIG_CLASS UMoviePipelinePrimaryConfig
#elif __has_include("MoviePipelineMasterConfig.h")
#define MCP_MOVIE_PIPELINE_CONFIG_HEADER "MoviePipelineMasterConfig.h"
#define MCP_MOVIE_PIPELINE_CONFIG_CLASS UMoviePipelineMasterConfig
#else
#error "MCP_HAS_MOVIE_RENDER_PIPELINE=1 but neither MoviePipelinePrimaryConfig.h nor MoviePipelineMasterConfig.h is present on the include path. Check that the Movie Render Pipeline module/plugin is installed."
#endif
#endif

#if MCP_ENGINE_AT_LEAST(5, 2)
#define MCP_GET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue) (Queue)->IsDirty()
#define MCP_SET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue, bDirty) \
  (Queue)->SetIsDirty(bDirty)
#else
#define MCP_GET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue) false
#define MCP_SET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue, bDirty) \
  do {                                                   \
    (void)(Queue);                                       \
    (void)(bDirty);                                      \
  } while (false)
#endif
