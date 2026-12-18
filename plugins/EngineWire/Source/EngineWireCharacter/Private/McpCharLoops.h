// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The priority of the compilers' parallel loops (bake, sculpt, hard surface).

#include "CoreMinimal.h"
#include "Async/ParallelFor.h"

namespace McpCharLoops
{
/** A compiler's parallel loop off the game thread (a compile's worker) runs at background priority: its batches go to the
 *  engine's background workers and yield to the frame's own tasks, which the editor's tick waits on (queued behind a
 *  bake's batches on the foreground workers, they held the tick for seconds at a time). On the game thread (a test
 *  calling a compiler directly) it runs as any loop there. */
inline EParallelForFlags Flags()
{
	return IsInGameThread() ? EParallelForFlags::None : EParallelForFlags::BackgroundPriority;
}
} // namespace McpCharLoops
