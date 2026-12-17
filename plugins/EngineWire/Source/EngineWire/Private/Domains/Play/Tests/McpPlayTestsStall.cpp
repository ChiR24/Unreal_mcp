// Copyright (c) 2025 EngineWire Contributors
//
// Play tests (McpPlayTests.h): when a sampling test is stuck, so the runner ends it with an error instead of waiting on
// game time that does not come.

#include "Domains/Play/Tests/McpPlayTests.h"

#include "Application/ThrottleManager.h"
#include "AssetCompilingManager.h"
#if __has_include("IAssetCompilingManager.h") // the per-type manager, declared in a header of its own in later engines
#include "IAssetCompilingManager.h"
#endif
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/App.h"

namespace McpPlayTests
{
void FStallWatch::Start(double Real, double WorldReal)
{
    LastNow = 0.0;
    LastAdvanceReal = Real;
    LastWorldReal = WorldReal;
}

bool FStallWatch::Stepped(double WorldReal)
{
    if (WorldReal <= LastWorldReal)
    {
        return false;
    }
    LastWorldReal = WorldReal;
    return true;
}

FString FStallWatch::Check(double Now, double Real, int32 Frames, double End, double Fps)
{
    if (Now > LastNow + 1e-9)
    {
        LastNow = Now;
        LastAdvanceReal = Real;
    }
    else if (Real - LastAdvanceReal > StallTimeoutSeconds)
    {
        return FString::Printf(TEXT("Error: game time stopped advancing at %.2f s of Play for %.0f s."), Now, StallTimeoutSeconds);
    }
    if (Frames <= FMath::CeilToInt((2.0 * End + 2.0) * Fps))
    {
        return FString();
    }
    return Now + 1e-6 >= End
        ? FString::Printf(TEXT("Error: the samples due by %.2f s were not taken in %d frames (no frame captured the sky a look sample needs)."), End, Frames)
        : FString::Printf(TEXT("Error: game time reached only %.2f s of %.2f s in %d frames at %g fps."),
                          Now, End, Frames, Fps);
}

namespace
{
// What holds Slate in responsive mode, as far as Slate says: an open menu, a mouse capture, a mouse button held down.
FString DescribeSlateHold()
{
    if (!FSlateApplication::IsInitialized())
    {
        return TEXT("no Slate application");
    }
    FSlateApplication& Slate = FSlateApplication::Get();
    TArray<FString> Holds;
    if (Slate.AnyMenusVisible())
    {
        Holds.Add(TEXT("a menu is open"));
    }
    if (Slate.HasAnyMouseCaptor())
    {
        Holds.Add(TEXT("a widget holds the mouse capture"));
    }
    if (Slate.GetPressedMouseButtons().Num() > 0)
    {
        Holds.Add(FString::Printf(TEXT("%d mouse button(s) are down"), Slate.GetPressedMouseButtons().Num()));
    }
    if (Slate.IsDragDropping())
    {
        Holds.Add(TEXT("a drag is under way"));
    }
    return Holds.IsEmpty() ? FString(TEXT("no menu, mouse capture, held button or drag: an animation only a painted frame ends, such as a drawer opening in an editor that never paints"))
                           : FString::Join(Holds, TEXT(", "));
}
}

FString DescribeStillTime(const UWorld* World)
{
    if (!World)
    {
        return FString();
    }
    // The editor ticks Play only while Slate allows expensive tasks: in responsive mode (an asset compile the engine
    // holds it for, a menu, a drag, a notification fading in) it skips the game's tick, and the world does not step,
    // whether or not it stepped before the hold began (its last step's DeltaRealTimeSeconds stays).
    if (!FSlateThrottleManager::Get().IsAllowingExpensiveTasks())
    {
        FString Compiling;
#if MCP_HAS_ASSET_COMPILING_MANAGER_LIST
        for (const IAssetCompilingManager* Manager : FAssetCompilingManager::Get().GetRegisteredManagers())
        {
            if (Manager && Manager->GetNumRemainingAssets() > 0)
            {
                Compiling += FString::Printf(TEXT("%s%d %s"), Compiling.IsEmpty() ? TEXT(": ") : TEXT(", "),
                                             Manager->GetNumRemainingAssets(), *Manager->GetAssetTypeName().ToString());
            }
        }
#endif
        const int32 Remaining = FAssetCompilingManager::Get().GetNumRemainingAssets();
        return Remaining > 0
            ? FString::Printf(TEXT(" The editor ticked no Play frame: Slate holds responsive mode while %d asset(s) still compile%s."), Remaining, *Compiling)
            : FString::Printf(TEXT(" The editor ticked no Play frame: Slate holds responsive mode (%s)."), *DescribeSlateHold());
    }
    const AWorldSettings* Settings = World->GetWorldSettings(false, false);
    if (Settings && Settings->GetPauserPlayerState())
    {
        return FString::Printf(TEXT(" The game is paused (SetGamePaused, by %s)."), *Settings->GetPauserPlayerState()->GetName());
    }
    if (World->bDebugPauseExecution)
    {
        return TEXT(" Play is paused in the editor (pause, or a Blueprint breakpoint).");
    }
    if (World->IsPaused())
    {
        return TEXT(" The world holds its time while a level change or streaming load finishes.");
    }
    const float Dilation = Settings ? Settings->GetEffectiveTimeDilation() : 1.0f;
    if (Dilation < 0.5f)
    {
        return FString::Printf(TEXT(" The game runs its time at %.3gx (time dilation)."), Dilation);
    }
    // Nothing in the game holds its time: the engine handed it frames too short to move it on.
    return FString::Printf(TEXT(" Each frame stepped the game %.4g s of %.4g s real (engine step %.4g s, fixed %s at %.4g s)."),
                           World->GetDeltaSeconds(), World->DeltaRealTimeSeconds, FApp::GetDeltaTime(),
                           FApp::UseFixedTimeStep() ? TEXT("on") : TEXT("off"), FApp::GetFixedDeltaTime());
}
}
