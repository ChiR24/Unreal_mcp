// Copyright (c) 2025 EngineWire Contributors
//
// The widgets of a Play a call started, while the window it plays in is minimized or hidden. Slate ticks a widget as it paints
// it, and paints no such window: a title card that clears itself after a Delay, a score that counts up and a widget animation
// stood still, and a game such a card had paused stayed paused. Each is ticked here as its paint would have ticked it.

#include "Domains/Play/McpPlaySession.h"

#include "Blueprint/UserWidget.h"
#include "Core/Requests/McpInflightLedger.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SWindow.h"

namespace McpPlaySession
{
namespace PlayWidgetsParts // named: a unity blob merges files, and anonymous helper names collide
{
FDelegateHandle GTicksWidgets;

// An editor with no renderer (-NullRHI): the engines that have this switch paint no window there while it is on, as it is by
// default; the older ones paint, and so tick, every widget.
bool PaintsNothing()
{
    static const IConsoleVariable* const Skips = IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.SkipWidgetDrawingInHeadlessMode"));
    return !FApp::CanEverRender() && Skips && Skips->GetBool();
}

// Whether Widget sits, with nothing hidden above it, in a window Slate leaves out (FSlateApplication::DrawWindowAndChildren).
// One with no window of the desktop behind it (a widget component's) is drawn by its owner.
bool IsInUndrawnWindow(const TSharedRef<SWidget>& Widget)
{
    for (TSharedPtr<SWidget> Each = Widget; Each.IsValid(); Each = Each->GetParentWidget())
    {
        if (Each->Advanced_IsWindow())
        {
            const TSharedPtr<SWindow> Window = StaticCastSharedPtr<SWindow>(Each);
            return Window->GetNativeWindow().IsValid() &&
                   (PaintsNothing() || !Window->IsVisible() || Window->IsWindowMinimized());
        }
        if (!Each->GetVisibility().IsVisible())
        {
            return false;
        }
    }
    return false;
}

void TickUnpainted(const float DeltaSeconds)
{
    const UWorld* Play = RunsForCall() ? McpHandlerUtils::GetPlayWorld() : nullptr;
    if (!Play || FSlateApplication::Get().IsRenderingOffScreen()) // off screen every window is painted
    {
        return;
    }
    if (Play->bDebugPauseExecution)
    {
        // Held between two steps. While no call runs or comes the editor rests: with a fixed time step the engine never
        // waits, and went through the same moment a hundred times a second on five cores.
        FMcpInflightLedger& Calls = FMcpInflightLedger::Get();
        FString Call;
        double Since = 0.0;
        if (Calls.SecondsSinceCall() > 1.0 && !Calls.NewestWaiting(Call, Since))
        {
            FPlatformProcess::SleepNoStats(0.03f);
        }
        return;
    }
    // All of them first: a widget's tick may make or remove others.
    TArray<TSharedRef<SWidget>> Due;
    for (TObjectIterator<UUserWidget> It; It; ++It)
    {
        const TSharedPtr<SWidget> Widget = IsValid(*It) && It->GetWorld() == Play ? It->GetCachedWidget() : nullptr;
        if (Widget.IsValid() && Widget->GetCanTick() && IsInUndrawnWindow(Widget.ToSharedRef()))
        {
            Due.Add(Widget.ToSharedRef());
        }
    }
    for (const TSharedRef<SWidget>& Widget : Due)
    {
        Widget->Tick(Widget->GetTickSpaceGeometry(), FSlateApplication::Get().GetCurrentTime(), DeltaSeconds);
    }
}
} // namespace PlayWidgetsParts

void WatchWidgets(const bool bWatch)
{
    using namespace PlayWidgetsParts;
    if (!FSlateApplication::IsInitialized())
    {
        return;
    }
    FSlateApplication::Get().OnPostTick().Remove(GTicksWidgets);
    GTicksWidgets = bWatch ? FSlateApplication::Get().OnPostTick().AddStatic(&TickUnpainted) : FDelegateHandle();
}
} // namespace McpPlaySession
