// Copyright (c) 2025 EngineWire Contributors
//
// The mine's thread and its reply (McpWriteMine.h LaunchMine): one at a time, and none left running or queued when the
// module goes (StopMining), as McpDenseSearch::Shutdown waits for its build.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"

#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

namespace McpWriteContracts
{
namespace
{
constexpr double MaxReplyWaitSeconds = 10.0;

struct FMineJob
{
    FCriticalSection Lock;
    TFuture<void> Worker;
    TSharedPtr<std::atomic<bool>> Stop;
    std::atomic<bool> bBusy{false}; // from the launch until its reply ran on the game thread
    bool bClosed = false;
};

FMineJob& MineJob()
{
    static FMineJob Job;
    return Job;
}
} // namespace

bool LaunchMine(const TSharedPtr<std::atomic<bool>>& Stop, TFunction<TFunction<void()>()> Work)
{
    FMineJob& Job = MineJob();
    FScopeLock Guard(&Job.Lock);
    if (Job.bClosed || Job.bBusy.load())
    {
        return false;
    }
    Job.bBusy = true;
    Job.Stop = Stop;
    // A thread of its own: the mine can take an hour, and a task-graph worker held that long is one the editor lacks.
    Job.Worker = Async(EAsyncExecution::Thread, [Work = MoveTemp(Work)]() {
        TFunction<void()> Reply = Work();
        FMineJob& Done = MineJob();
        FScopeLock Closing(&Done.Lock);
        if (Done.bClosed)
        {
            Done.bBusy = false; // the module is going: no reply is queued to run after it
            return;
        }
        AsyncTask(ENamedThreads::GameThread, [Reply = MoveTemp(Reply)]() {
            Reply();
            MineJob().bBusy = false;
        });
    });
    return true;
}

void StopMining()
{
    FMineJob& Job = MineJob();
    TFuture<void> Worker;
    {
        FScopeLock Guard(&Job.Lock);
        Job.bClosed = true;
        if (Job.Stop.IsValid()) Job.Stop->store(true); // ends the mine at its next run or capability
        Worker = MoveTemp(Job.Worker);
    }
    if (Worker.IsValid()) Worker.Wait();
    // A reply the worker queued before the close runs now, while its code is still loaded.
    const double Until = FPlatformTime::Seconds() + MaxReplyWaitSeconds;
    while (Job.bBusy.load() && IsInGameThread() && FPlatformTime::Seconds() < Until)
    {
        FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
        FPlatformProcess::Sleep(0.01f);
    }
}
} // namespace McpWriteContracts
