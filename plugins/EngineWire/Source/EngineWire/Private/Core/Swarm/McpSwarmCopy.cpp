// Copyright (c) 2025 EngineWire Contributors
//
// An actor's copy text and pasting it back (McpSwarm.h): what a rollback or a shelved branch puts back in the level.
// The copy is taken whenever a caller deletes an actor it follows, so it reads the selection and puts it back exactly:
// no caller's delete clears or changes what anyone has selected, in its own levels or another team's.

#include "Core/Swarm/McpSwarm.h"

#include "Components/ActorComponent.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "GameFramework/Actor.h"
#include "Model.h"

namespace McpSwarm
{
namespace
{
// The selected BSP surfaces of the copied level's persistent model, unmarked while the copy is written and marked again
// when it is done. The level exporter writes the first selected surface of that model into every copy, and a paste
// applies it to each surface selected then, so a copy of one actor must carry none. The flags are set back exactly and
// without Modify: no level, whoever's it is, is changed, dirtied or put in the caller's undo step, and its surfaces stay
// selected as they were.
struct FSwarmSurfacesAside
{
	explicit FSwarmSurfacesAside(UModel* InModel)
		: Model(InModel)
	{
		for (int32 Index = 0; Model && Index < Model->Surfs.Num(); ++Index)
		{
			if (Model->Surfs[Index].PolyFlags & PF_Selected)
			{
				Selected.Add(Index);
				Model->Surfs[Index].PolyFlags &= ~PF_Selected;
			}
		}
	}

	~FSwarmSurfacesAside()
	{
		for (const int32 Index : Selected)
		{
			Model->Surfs[Index].PolyFlags |= PF_Selected;
		}
	}

	FSwarmSurfacesAside(const FSwarmSurfacesAside&) = delete;
	FSwarmSurfacesAside& operator=(const FSwarmSurfacesAside&) = delete;

	UModel* Model;
	TArray<int32> Selected;
};
} // namespace

FString CopyText(AActor& Actor)
{
	// As the editor copies a selection of this one actor (its level exporter writes the map around it), so it pastes back.
	UWorld* World = Actor.GetWorld();
	USelection* SelectedActors = GEditor ? GEditor->GetSelectedActors() : nullptr;
	USelection* SelectedComponents = GEditor ? GEditor->GetSelectedComponents() : nullptr;
	if (!World || !SelectedActors || !SelectedComponents)
	{
		return FString();
	}
	// The actors and components selected now, whoever's level they lie in, are selected again after the copy. The editor
	// is told of none of it: the selection ends as it began. A selected component would make the copy one of components,
	// and another actor selected would be copied too (or, outside the current level, stop the copy with a dialog), so
	// both are set aside while it is taken. BSP surfaces are never deselected (FSwarmSurfacesAside).
	TArray<AActor*> ActorsBefore;
	TArray<UActorComponent*> ComponentsBefore;
	SelectedActors->GetSelectedObjects<AActor>(ActorsBefore);
	SelectedComponents->GetSelectedObjects<UActorComponent>(ComponentsBefore);
	FString Text;
	{
		const FSwarmSurfacesAside Surfaces(World->GetModel());
		GEditor->SelectNone(false, false, false);
		GEditor->SelectActor(&Actor, true, false, true);
		GEditor->edactCopySelected(World, &Text);
		GEditor->SelectNone(false, false, false);
	}
	for (AActor* Each : ActorsBefore)
	{
		if (IsValid(Each))
		{
			GEditor->SelectActor(Each, true, false, true);
		}
	}
	for (UActorComponent* Each : ComponentsBefore)
	{
		if (IsValid(Each))
		{
			GEditor->SelectComponent(Each, true, false, true);
		}
	}
	return Text;
}

TArray<AActor*> Paste(const FString& Text)
{
	TArray<AActor*> Pasted;
	if (UWorld* World = McpHandlerUtils::GetEditorWorld())
	{
		// The engine's paste makes what it pasted the selection (a failed paste leaves it as it was): another team's
		// selected actors, kept by the clear, are selected again after it, and the editor told.
		const TArray<AActor*> Kept = McpHandlerUtils::DeselectReachableActors(false, true);
		GEditor->edactPasteSelected(World, false, false, false, &Text);
		GEditor->GetSelectedActors()->GetSelectedObjects<AActor>(Pasted);
		Pasted.RemoveAll([&Kept](const AActor* Actor) { return Kept.Contains(Actor); });
		McpHandlerUtils::SelectKeptActorsAgain(Kept);
	}
	return Pasted;
}
} // namespace McpSwarm
