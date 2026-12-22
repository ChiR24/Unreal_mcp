// The player's input while a call holds the game paused (control_editor pause, step_frame). A player controller ticks through
// a pause, so that a game's own pause menu can be worked. Under the editor's pause that used up what the next stepped frame
// should have seen: a key pressed between two steps was new in a frame no actor ran, so logic that asks for it (Was Input Key
// Just Pressed, an Input Key event) never saw it, and Enhanced Input ended every action that was held, so a jump held across
// two step_frame calls was cut short. The world stands still there, so its input waits with it: the controllers do not tick in
// such a frame, and the key events queue up for the next one that runs. The game's own pause is left as it is.

#include "Domains/Play/McpPlaySession.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

namespace McpPlaySession
{
namespace
{
TWeakObjectPtr<UWorld> GPausedWorld;
TArray<TWeakObjectPtr<APlayerController>> GWaiting; // those whose tick through a pause is off for now
FDelegateHandle GBeforeTick;

void LetGo()
{
    for (const TWeakObjectPtr<APlayerController>& Each : GWaiting)
    {
        if (APlayerController* Player = Each.Get())
        {
            Player->PrimaryActorTick.bTickEvenWhenPaused = true;
        }
    }
    GWaiting.Reset();
}

void BeforeWorldTick(UWorld* World, ELevelTick, float)
{
    if (GPausedWorld.IsValid() && World != GPausedWorld.Get())
    {
        return; // another world of the session, or the editor's
    }
    if (!World || !World->bDebugPauseExecution)
    {
        LetGo(); // this frame runs, and with it a pause menu of the game's own
        if (!World || !World->bDebugFrameStepExecution)
        {
            StopWaitingInput(); // resumed, or the session is over
        }
        return;
    }
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
    {
        APlayerController* Player = It->Get();
        if (Player && Player->PrimaryActorTick.bTickEvenWhenPaused)
        {
            Player->PrimaryActorTick.bTickEvenWhenPaused = false;
            GWaiting.Add(Player);
        }
    }
}
} // namespace

void StopWaitingInput()
{
    LetGo();
    FWorldDelegates::OnWorldTickStart.Remove(GBeforeTick);
    GBeforeTick.Reset();
}

void KeepInputWaiting(UWorld& World)
{
    if (GPausedWorld.Get() != &World)
    {
        LetGo();
        GPausedWorld = &World;
    }
    if (!GBeforeTick.IsValid())
    {
        GBeforeTick = FWorldDelegates::OnWorldTickStart.AddStatic(&BeforeWorldTick);
    }
}

void PauseByCall(UWorld& World)
{
    World.bDebugPauseExecution = true;
    KeepInputWaiting(World);
}

void StepByCall(UWorld& World)
{
    World.bDebugFrameStepExecution = true;
    World.bDebugPauseExecution = false;
    KeepInputWaiting(World);
}
} // namespace McpPlaySession
