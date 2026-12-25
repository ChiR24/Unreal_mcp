#pragma once
#include "McpPCGPrivate.h"
#if MCP_HAS_PCG
#include "Engine/Level.h"

namespace McpPCGHandlers
{
// bGenerated can still be true from a prior run. Require our own completion, and reject a new start even on the same graph.
struct FGeneration
{
    TWeakObjectPtr<UPCGComponent> Component;
    TWeakObjectPtr<UPCGGraph> Graph;
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ULevel> Level;
    TWeakObjectPtr<AActor> Owner;
    FDelegateHandle Began, Ended, Aborted, Cleaned;
    bool bFinished = false, bSuperseded = false;
    FPCGTaskId Task = InvalidPCGTaskId;
    FGeneration(const FGeneration&) = delete;
    FGeneration& operator=(const FGeneration&) = delete;
    explicit FGeneration(UPCGComponent& C, bool bForce) : Component(&C), Graph(C.GetGraph()), World(C.GetWorld()), Owner(C.GetOwner())
    {
        if (!World.IsValid() || !Owner.IsValid() || !Graph.IsValid() || C.IsGenerating()) return;
        Level = World->GetCurrentLevel();
        // The first start is ours. Register before GenerateLocal so synchronous cancellation or a
        // reentrant second start cannot turn the next generation into this request's completion.
        Began = C.OnPCGGraphStartGeneratingDelegate.AddLambda([this](UPCGComponent* Live) {
            if (Task != InvalidPCGTaskId) bSuperseded = true;
            else Task = Live->GetGenerationTaskId();
        });
        Ended = C.OnPCGGraphGeneratedDelegate.AddLambda([this](UPCGComponent*) { bFinished = Task != InvalidPCGTaskId; });
        Aborted = C.OnPCGGraphCancelledDelegate.AddLambda([this](UPCGComponent*) { bSuperseded = true; });
        Cleaned = C.OnPCGGraphCleanedDelegate.AddLambda([this](UPCGComponent* Live) {
            // A forced regeneration cleans the previous result as a dependency of our own task.
            if (!Live->IsGenerating() || Live->GetGenerationTaskId() != Task) bSuperseded = true;
        });
#if MCP_HAS_PCG_LOCAL_TASK_ID
        const FPCGTaskId Scheduled = C.GenerateLocalGetTaskId(bForce);
#else
        C.GenerateLocal(bForce);
        const FPCGTaskId Scheduled = C.GetGenerationTaskId();
#endif
        bSuperseded |= Scheduled == InvalidPCGTaskId || Scheduled != Task;
        if (bSuperseded) Task = InvalidPCGTaskId;
    }
    ~FGeneration()
    {
        if (UPCGComponent* C = Component.Get(); C && Began.IsValid()) {
            C->OnPCGGraphStartGeneratingDelegate.Remove(Began);
            C->OnPCGGraphGeneratedDelegate.Remove(Ended);
            C->OnPCGGraphCancelledDelegate.Remove(Aborted);
            C->OnPCGGraphCleanedDelegate.Remove(Cleaned);
        }
    }
    bool Current(UWorld* Now) const {
        return Now && World.Get() == Now && Level.IsValid() && Now->GetCurrentLevel() == Level.Get() &&
            !bSuperseded && Task != InvalidPCGTaskId && Component.IsValid() && Component->GetWorld() == Now &&
            (!Component->IsGenerating() || Component->GetGenerationTaskId() == Task) &&
            Owner.IsValid() && Component->GetOwner() == Owner.Get() && Graph.IsValid() && Graph.Get() == Component->GetGraph();
    }
    bool Complete(UWorld* Now) const {
        return Current(Now) && bFinished && !Component->IsGenerating() && Component->bGenerated;
    }
};
}
#endif
