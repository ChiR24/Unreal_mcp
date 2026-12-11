#include "MCP/Transport/McpNativeTransportIOPool.h"

#include "Async/Async.h"
#include "Misc/QueuedThreadPool.h"
#include "MCP/Transport/McpNativeTransportPrivate.h"

void FMcpNativeTransportIOPool::Start(int32 Threads)
{
	FScopeLock Lock(&Mutex);
	if (Pool)
	{
		return;
	}
	FQueuedThreadPool* Made = FQueuedThreadPool::Allocate();
	if (Made->Create(Threads, 1024 * 1024, TPri_Normal, TEXT("McpNativeIO")))
	{
		Pool = Made;
		return;
	}
	delete Made;
	UE_LOG(LogMcpNativeTransport, Warning, TEXT("No threads of its own for the MCP server; it shares the engine's worker pool"));
}

void FMcpNativeTransportIOPool::Stop()
{
	FQueuedThreadPool* Ending = nullptr;
	{
		FScopeLock Lock(&Mutex);
		Swap(Ending, Pool);
	}
	if (Ending)
	{
		Ending->Destroy();
		delete Ending;
	}
}

void FMcpNativeTransportIOPool::Run(TUniqueFunction<void()> Work)
{
	FScopeLock Lock(&Mutex);
	if (Pool)
	{
		AsyncPool(*Pool, MoveTemp(Work));
		return;
	}
	Async(EAsyncExecution::ThreadPool, MoveTemp(Work));
}
