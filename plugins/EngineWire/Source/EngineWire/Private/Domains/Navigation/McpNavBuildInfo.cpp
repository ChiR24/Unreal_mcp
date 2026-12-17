#include "Domains/Navigation/McpNavPrivate.h"

#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace McpNavigationHandlers
{
namespace
{
// The locks Build() refuses under (NavigationSystem.cpp, 5.0 to 5.8): every one but the editor's no-auto-update lock.
constexpr uint8 NavBuildRefusingLocks = static_cast<uint8>(~ENavigationBuildLock::NoUpdateInEditor);

// The lock an editor world's nav system takes as its map loads (DoInitialSetup). It lifts by itself once no asset has
// been compiling for 2 s and 16 ticks (RegisterDelayedUnlock), with no rebuild and its dirty areas dropped, so bounds
// placed right after create_level never build until something builds again. 0 on an engine without it.
#if MCP_HAS_NAV_ASYNC_LOAD_LOCK
constexpr uint8 NavPostLoadLock = static_cast<uint8>(ENavigationBuildLock::AsyncLoadLock);
#else
constexpr uint8 NavPostLoadLock = 0;
#endif
constexpr uint8 NavOtherRefusingLocks = static_cast<uint8>(NavBuildRefusingLocks & ~NavPostLoadLock);

// How long a rebuild waits for the post-load lock: the engine's own floor is 2 s of idle, and a map whose assets are
// still compiling holds it longer. Past this the lock is not lifting (assets keep compiling), and the caller is told so.
constexpr double NavPostLoadWaitSeconds = 60.0;

// Build() returns at once, with a log warning only, with nowhere to build: refused instead, true once sent.
bool RefuseWithoutNavBounds(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket,
    UNavigationSystemV1& NavSys)
{
    if (NavSys.IsThereAnywhereToBuildNavigation())
    {
        return false;
    }
    Self->SendAutomationError(Socket, RequestId,
        TEXT("There is nowhere to build navigation: the level has no NavMeshBoundsVolume. Add one (manage_level_structure create_nav_mesh_bounds_volume), then rebuild."),
        TEXT("NO_NAV_BOUNDS"));
    return true;
}

void NavBuildAndReply(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket,
    UNavigationSystemV1& NavSys, double WaitedSeconds)
{
    // Checked again here: the last bounds volume may have been deleted while a rebuild waited for the load lock.
    if (RefuseWithoutNavBounds(Self, RequestId, Socket, NavSys))
    {
        return;
    }
    // Build() blocks until every nav data is built.
    NavSys.Build();
    const bool bHasNavMesh = Cast<ARecastNavMesh>(NavSys.GetDefaultNavDataInstance()) != nullptr;

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetBoolField(TEXT("rebuilding"), NavSys.IsNavigationBuildInProgress());
    Result->SetBoolField(TEXT("hasNavMesh"), bHasNavMesh);
    if (WaitedSeconds > 0.0)
    {
        Result->SetNumberField(TEXT("waitedForLoadLockSeconds"), WaitedSeconds);
    }
    Self->SendAutomationResponse(Socket, RequestId, true,
        bHasNavMesh ? TEXT("Navigation built") : TEXT("Navigation built, but no nav mesh came of it"), Result);
}

bool EditorBusyForNavBuild()
{
    return IsAsyncLoading() || IsGarbageCollecting() || UE::IsSavingPackage();
}

void SendNavBuildLocked(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket)
{
    Self->SendAutomationError(Socket, RequestId,
        TEXT("Navigation building is locked (levels are still loading or streaming in); nothing was built. Try again once they have loaded."),
        TEXT("NAV_BUILD_LOCKED"));
}

// Polls until only the post-load lock is gone, then builds inside the request's own brackets. Another lock taken in
// the meantime (a level streaming in) refuses as it would have at the start.
void AwaitNavPostLoadUnlock(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket,
    UNavigationSystemV1* NavSys)
{
    const TWeakObjectPtr<UEngineWireSubsystem> WeakSelf(Self);
    const TWeakObjectPtr<UNavigationSystemV1> WeakNav(NavSys);
    const double Start = FPlatformTime::Seconds();
    Self->SendProgressUpdate(RequestId, 0.0f, TEXT("Waiting for the map load's navigation lock to lift before building."), true);
    // When the post-load lock was first seen lifted: the editor may stay busy after it, and that wait is not the lock's.
    double LockLifted = -1.0;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakSelf, WeakNav, RequestId, Socket, Start, LockLifted](float) mutable
    {
        UEngineWireSubsystem* Bridge = WeakSelf.Get();
        if (!Bridge)
        {
            return false;
        }
        UNavigationSystemV1* Nav = WeakNav.Get();
        const double Waited = FPlatformTime::Seconds() - Start;
        const bool bPostLoadOnly = Nav && Nav->IsNavigationBuildingLocked(NavBuildRefusingLocks)
            && !Nav->IsNavigationBuildingLocked(NavOtherRefusingLocks);
        if (!bPostLoadOnly && LockLifted < 0.0)
        {
            LockLifted = Waited;
        }
        // Building while assets load, save or are collected is unsafe: that waits within the same bound.
        if ((bPostLoadOnly || EditorBusyForNavBuild()) && Waited < NavPostLoadWaitSeconds)
        {
            return true;
        }
        const double LockWaited = LockLifted < 0.0 ? Waited : LockLifted;
        Bridge->RunLatentReply(RequestId, TEXT("manage_ai rebuild_navigation"), [Bridge, WeakNav, RequestId, Socket, Waited, LockWaited, bPostLoadOnly]()
        {
            UNavigationSystemV1* Current = WeakNav.Get();
            if (!Current)
            {
                // The world it belonged to was closed while it waited (another level loaded).
                Bridge->SendAutomationError(Socket, RequestId,
                    TEXT("The level's navigation system went away while waiting for its load lock to lift (another level was loaded); nothing was built."),
                    TEXT("NO_NAV_SYS"));
            }
            else if (bPostLoadOnly && Current->IsNavigationBuildingLocked(NavBuildRefusingLocks)
                && !Current->IsNavigationBuildingLocked(NavOtherRefusingLocks))
            {
                Bridge->SendAutomationError(Socket, RequestId, FString::Printf(
                    TEXT("Navigation building stayed locked after the map load for %.0f s (assets are still compiling); nothing was built. Rebuild once compiling has finished."),
                    Waited), TEXT("NAV_BUILD_LOCKED"));
            }
            else if (Current->IsNavigationBuildingLocked(NavBuildRefusingLocks))
            {
                SendNavBuildLocked(Bridge, RequestId, Socket);
            }
            else if (EditorBusyForNavBuild())
            {
                Bridge->SendAutomationError(Socket, RequestId, FString::Printf(
                    TEXT("The editor was still loading, saving or collecting garbage after %.0f s; nothing was built. Rebuild once it is idle."),
                    Waited), TEXT("EDITOR_BUSY"));
            }
            else
            {
                NavBuildAndReply(Bridge, RequestId, Socket, *Current, LockWaited);
            }
        });
        return false;
    }), 0.1f);
}
}

bool HandleRebuildNavigation(
    UEngineWireSubsystem* Self,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("No editor world available"), TEXT("NO_WORLD"));
        return true;
    }

    UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    if (!NavSys)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("Navigation system not available"), TEXT("NO_NAV_SYS"));
        return true;
    }

    // Build() returns at once, with a log warning only, with nowhere to build or under a refusing lock.
    if (RefuseWithoutNavBounds(Self, RequestId, Socket, *NavSys))
    {
        return true;
    }
    if (NavSys->IsNavigationBuildingLocked(NavOtherRefusingLocks))
    {
        SendNavBuildLocked(Self, RequestId, Socket);
        return true;
    }
    if (NavSys->IsNavigationBuildingLocked(NavBuildRefusingLocks))
    {
        // Only the post-load lock, which lifts by itself: wait it out rather than refuse a level that just loaded.
        AwaitNavPostLoadUnlock(Self, RequestId, Socket, NavSys);
        return true;
    }
    NavBuildAndReply(Self, RequestId, Socket, *NavSys, 0.0);
    return true;
}

bool HandleGetNavigationInfo(
    UEngineWireSubsystem* Self,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("No editor world available"), TEXT("NO_WORLD"));
        return true;
    }

    UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    TSharedPtr<FJsonObject> NavInfo = McpHandlerUtils::CreateResultObject();

    if (NavSys)
    {
        ARecastNavMesh* NavMesh = Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance());
        if (NavMesh)
        {
            NavInfo->SetNumberField(TEXT("agentRadius"), NavMesh->AgentRadius);
            NavInfo->SetNumberField(TEXT("agentHeight"), NavMesh->AgentHeight);
            NavInfo->SetNumberField(TEXT("agentMaxSlope"), NavMesh->AgentMaxSlope);
            NavInfo->SetNumberField(TEXT("tileSizeUU"), NavMesh->TileSizeUU);
            const FNavMeshResolution Resolution = McpNavMeshResolution(NavMesh);
            NavInfo->SetNumberField(TEXT("cellSize"), Resolution.CellSize);
            NavInfo->SetNumberField(TEXT("cellHeight"), Resolution.CellHeight);
            NavInfo->SetNumberField(TEXT("agentStepHeight"), Resolution.AgentMaxStepHeight);
        }
        NavInfo->SetBoolField(TEXT("isNavigationBuildInProgress"), NavSys->IsNavigationBuildInProgress());
    }

    int32 NavLinkCount = 0;
    for (TActorIterator<ANavLinkProxy> It(World); It; ++It)
    {
        NavLinkCount++;
    }
    NavInfo->SetNumberField(TEXT("navLinkCount"), NavLinkCount);

    int32 BoundsVolumeCount = 0;
    for (TActorIterator<ANavMeshBoundsVolume> It(World); It; ++It)
    {
        BoundsVolumeCount++;
    }
    NavInfo->SetNumberField(TEXT("boundsVolumes"), BoundsVolumeCount);
    Result->SetObjectField(TEXT("navMeshInfo"), NavInfo);

    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Navigation info retrieved"), Result);
    return true;
}
}
