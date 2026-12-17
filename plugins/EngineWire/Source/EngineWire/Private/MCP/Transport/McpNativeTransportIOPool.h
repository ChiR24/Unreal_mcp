#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

class FQueuedThreadPool;

/**
 * The MCP server's own threads for connection handlers and socket writes. They used to run on the engine's shared
 * worker pool, and a long ParallelFor or background job there (a contract mine, a bake) took every worker: a poll sat
 * unanswered for ten minutes and the client gave up. Work handed in before Start or after Stop runs on the shared pool.
 */
class FMcpNativeTransportIOPool
{
public:
	~FMcpNativeTransportIOPool() { Stop(); }
	void Start(int32 Threads);
	/** Waits for the work running now; call it once the handlers and writes have drained. */
	void Stop();
	void Run(TUniqueFunction<void()> Work);

private:
	FQueuedThreadPool* Pool = nullptr;
	FCriticalSection Mutex;
};
