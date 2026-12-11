#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

#include "Foundation/McpCapabilityPrincipal.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LevelEditorViewport.h"
#include "UnrealClient.h"
#include "Subsystems/EditorActorSubsystem.h"

// The one place EngineWire reads the editor's worlds as the engine holds them; everything else asks the functions here.
namespace
{
uint32 GWorldsWithheld = 0; // raised on the game thread only: a world is withheld only from a request running there
}

namespace McpHandlerUtils
{
UWorld* HeldWorld(UWorld* World)
{
	if (!World || McpCapabilityPrincipal::ActiveRequestPermitsObject(World))
	{
		return World;
	}
	++GWorldsWithheld;
	return nullptr;
}

const TCHAR* const WithheldEditorMessage = TEXT("This caller is held to some of the project's paths, and the level open in "
	"the editor, or the editor's own windows, show content outside them, so this call was not given them.");

bool EditorWindowsWithheld()
{
	if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		return false;
	}
	++GWorldsWithheld;
	return true;
}

uint32 WorldsWithheld()
{
	return GWorldsWithheld;
}

UWorld* GetEditorWorldUnheld()
{
	return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
}

UWorld* GetEditorWorld()
{
	return HeldWorld(GetEditorWorldUnheld());
}

UWorld* GetPlayWorld()
{
	return HeldWorld(GEditor ? GEditor->PlayWorld.Get() : nullptr);
}

bool IsPlaySessionRunning()
{
	return GEditor && GEditor->PlayWorld;
}

UWorld* GetPlayOrEditorWorld()
{
	// A play world copies the editor world's map, so it is withheld exactly when the editor world is: never the editor
	// world in place of a withheld play world.
	return IsPlaySessionRunning() ? GetPlayWorld() : GetEditorWorld();
}

TArray<const FWorldContext*> GetEngineWorldContexts()
{
	TArray<const FWorldContext*> Contexts;
	if (GEngine)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (!Context.World() || HeldWorld(Context.World()))
			{
				Contexts.Add(&Context);
			}
		}
	}
	return Contexts;
}

TArray<AActor*> GetAllLevelActors()
{
	UEditorActorSubsystem* Actors = GEditor ? GEditor->GetEditorSubsystem<UEditorActorSubsystem>() : nullptr;
	return Actors && GetEditorWorld() ? Actors->GetAllLevelActors() : TArray<AActor*>();
}

TArray<AActor*> GetSelectedActors()
{
	TArray<AActor*> Selected;
	if (USelection* Selection = GEditor ? GEditor->GetSelectedActors() : nullptr)
	{
		Selection->GetSelectedObjects<AActor>(Selected);
	}
	Selected.RemoveAll([](const AActor* Actor) { return !Actor || !HeldWorld(Actor->GetWorld()); });
	return Selected;
}

FLevelEditorViewportClient* GetLevelEditingViewportClient(bool bLastKeyFirst)
{
	FLevelEditorViewportClient* Client = bLastKeyFirst && GLastKeyLevelEditingViewportClient
		? GLastKeyLevelEditingViewportClient
		: GCurrentLevelEditingViewportClient;
	return Client && HeldWorld(Client->GetWorld()) ? Client : nullptr;
}

TArray<FLevelEditorViewportClient*> GetLevelViewportClients()
{
	TArray<FLevelEditorViewportClient*> Clients;
	if (GEditor)
	{
		for (FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
		{
			if (Client && HeldWorld(Client->GetWorld()))
			{
				Clients.Add(Client);
			}
		}
	}
	return Clients;
}

FViewport* GetActiveViewport()
{
	FViewport* Viewport = GEditor ? GEditor->GetActiveViewport() : nullptr;
	FViewportClient* Client = Viewport ? Viewport->GetClient() : nullptr;
	return Client && HeldWorld(Client->GetWorld()) ? Viewport : nullptr;
}

FViewport* GetPlayViewport()
{
	return GetPlayWorld() ? GEditor->GetPIEViewport() : nullptr;
}
} // namespace McpHandlerUtils
