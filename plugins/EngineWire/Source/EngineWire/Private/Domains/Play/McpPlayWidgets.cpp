// Copyright (c) 2025 EngineWire Contributors
//
// The widgets of a Play a call started, while the window it plays in is minimized or hidden. Slate ticks a widget as it paints
// it, and paints no such window: a title card that clears itself after a Delay, a score that counts up and a widget animation
// stood still, and a game such a card had paused stayed paused. Each is ticked here as its paint would have ticked it.
// And the window of a Play with a windowSize, set to show just that size (FitWindow), and the undo history cleared of the
// game's widgets as it ends (ForgetGameInUndo).

#include "Domains/Play/McpPlaySession.h"

#include "Blueprint/UserWidget.h"
#include "Core/Requests/McpInflightLedger.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Slate/SceneViewport.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SWindow.h"

namespace McpPlaySession
{
namespace PlayWidgetsParts // named: a unity blob merges files, and anonymous helper names collide
{
FDelegateHandle GTicksWidgets, GForgetsGame;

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

bool ForgetGameInUndo()
{
    for (int32 Index = GEditor && GEditor->Trans ? GEditor->Trans->GetQueueLength() - 1 : -1; Index >= 0; --Index)
    {
        TArray<UObject*> Held;
        GEditor->Trans->GetTransaction(Index)->GetTransactionObjects(Held);
        if (Held.ContainsByPredicate([](const UObject* Object) { return McpHandlerUtils::IsOfRunningGame(Object); }))
        {
            GEditor->ResetTransaction(NSLOCTEXT("EngineWire", "GameInUndo", "The undo history held a widget of the game that ended"));
            return true;
        }
    }
    return false;
}

void WatchWidgets(const bool bWatch)
{
    using namespace PlayWidgetsParts;
    FEditorDelegates::EndPIE.Remove(GForgetsGame);
    GForgetsGame = bWatch ? FEditorDelegates::EndPIE.AddLambda([](bool) { ForgetGameInUndo(); }) : FDelegateHandle();
    if (!FSlateApplication::IsInitialized())
    {
        return;
    }
    FSlateApplication::Get().OnPostTick().Remove(GTicksWidgets);
    GTicksWidgets = bWatch ? FSlateApplication::Get().OnPostTick().AddStatic(&TickUnpainted) : FDelegateHandle();
}

// The engine makes the window for a title bar of its default height, and the editor's own is lower: the picture came out two
// rows higher than asked for. Measured once it is laid out, the window is set right by the difference.
FString FitWindow()
{
    const UWorld* Play = McpHandlerUtils::GetPlayWorld();
    UGameViewportClient* Client = Play ? Play->GetGameViewport() : nullptr;
    const FSceneViewport* Picture = Client ? Client->GetGameViewport() : nullptr;
    const TSharedPtr<SWindow> Window = Client ? Client->GetWindow() : nullptr;
    const TOptional<FPlayInEditorSessionInfo> Session = GEditor->GetPlayInEditorSessionInfo();
    const ULevelEditorPlaySettings* Asked = nullptr;
    if (Session.IsSet())
    {
        Asked = Session->OriginalRequestParams.EditorPlaySettings;
    }
    if (!Picture || !Window.IsValid() || !Asked || !FApp::CanEverRender())
    {
        return FString();
    }
    const FIntPoint Is = Picture->GetSizeXY(), Want(Asked->NewWindowWidth, Asked->NewWindowHeight);
    if (Is == Want)
    {
        return FString();
    }
    if (Is != FIntPoint::ZeroValue) // else not laid out yet
    {
        Window->Resize(FVector2D(Window->GetClientSizeInScreen()) + FVector2D(Want - Is));
    }
    return FString::Printf(TEXT("The game's picture is %dx%d, not the %dx%d asked for: the desktop has no room for that window."), Is.X, Is.Y, Want.X, Want.Y);
}
} // namespace McpPlaySession
