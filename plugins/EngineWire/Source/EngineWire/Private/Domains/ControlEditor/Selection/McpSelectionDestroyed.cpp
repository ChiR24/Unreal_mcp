// Copyright (c) 2025 EngineWire Contributors
// An actor destroyed while it is selected leaves the editor's selection first, as the engine's own delete does
// (UEditorActorSubsystem::DestroyActors). UWorld::EditorDestroyActor and AActor::Destroy do not, and most writes here use
// them to replace what an earlier call built: the selection kept a handle to nothing, and the next undo or Play met an
// engine check on it that froze the editor for seconds. The engine announces every actor it destroys while the actor is
// still whole, so one listener covers every way to destroy one.
#include "Components/ActorComponent.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/Selection.h"
#include "GameFramework/Actor.h"
#include "Misc/DelayedAutoRegister.h"

namespace
{
void LeaveSelection(AActor* Actor)
{
    // A Blueprint compile takes an old instance out of the selection itself, and puts its new one in.
    if (!GEditor || !Actor || GIsReinstancing)
    {
        return;
    }
    for (UActorComponent* Component : Actor->GetComponents())
    {
        if (Component)
        {
            GEditor->GetSelectedComponents()->Deselect(Component);
        }
    }
    GEditor->GetSelectedActors()->Deselect(Actor);
}

FDelayedAutoRegisterHelper GLeaveSelection(EDelayedRegisterRunPhase::EndOfEngineInit, []
{
    if (GEngine)
    {
        GEngine->OnLevelActorDeleted().AddStatic(&LeaveSelection);
    }
});
} // namespace
