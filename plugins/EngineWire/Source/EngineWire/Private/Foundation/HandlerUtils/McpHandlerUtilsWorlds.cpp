#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

#include "Foundation/McpCapabilityPrincipal.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Level.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "GameFramework/Actor.h"
#include "LevelEditorViewport.h"
#include "Model.h"
#include "UnrealClient.h"
#include "UObject/Package.h"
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
	// Counted as WithheldEditorMessage says it: the level open in the editor, or a game copied from one. A preview counted
	// gave every held call a false reason, or a path refusal, while any asset editor or thumbnail was open. An editor world
	// of the transient package is no level either: the navigation probe keeps such worlds from the editor's start.
	const bool bLevel = World->WorldType == EWorldType::Editor || World->WorldType == EWorldType::PIE || World->WorldType == EWorldType::Game;
	if (bLevel && World->GetOutermost() != GetTransientPackage())
	{
		++GWorldsWithheld;
	}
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

const TCHAR* const LeftOutMessage = TEXT("A level outside the paths this caller may use is loaded; its actors were left out, named or not.");

bool HasLevelOutsideCaller(const UWorld* World)
{
	return World && World->GetLevels().ContainsByPredicate([](const ULevel* Level) { return !McpCapabilityPrincipal::ActiveRequestPermitsObject(Level); });
}

UWorld* GetEditorWorldUnheld()
{
	// None before the editor makes its world (early in startup), where asking for its context is fatal.
	if (GEditor)
	{
		for (const FWorldContext& Context : GEditor->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::Editor)
			{
				return Context.World();
			}
		}
	}
	return nullptr;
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

bool IsOfRunningGame(const UObject* Object)
{
	if (!Object || Object->GetPackage()->HasAnyPackageFlags(PKG_PlayInEditor))
	{
		return Object != nullptr;
	}
	const UGameInstance* Own = Cast<UGameInstance>(Object);
	const UGameInstance* Game = Own ? Own : Object->GetTypedOuter<UGameInstance>();
	return Game && !Game->IsTemplate(); // a game instance Blueprint's defaults are an asset's
}

bool CanOpenEditorWindows()
{
#if MCP_HAS_HEADLESS_WINDOW_CLOSE
	return true;
#else
	return FApp::CanEverRender();
#endif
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

TArray<AActor*> GetAllLevelActorsUnheld()
{
	UEditorActorSubsystem* Actors = GEditor ? GEditor->GetEditorSubsystem<UEditorActorSubsystem>() : nullptr;
	return Actors ? Actors->GetAllLevelActors() : TArray<AActor*>();
}

TArray<AActor*> GetAllLevelActors()
{
	// Each actor by its own level: an actor's world is the persistent map's, whichever team's sublevel holds it.
	return GetEditorWorld() ? GetAllLevelActorsUnheld().FilterByPredicate([](const AActor* Actor)
		{ return McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor); }) : TArray<AActor*>();
}

TArray<AActor*> GetSelectedActors()
{
	TArray<AActor*> Selected;
	if (USelection* Selection = GEditor ? GEditor->GetSelectedActors() : nullptr)
	{
		Selection->GetSelectedObjects<AActor>(Selected);
	}
	// A withheld world counts; an actor of another team's sublevel in a world the caller is given reads as absent.
	Selected.RemoveAll([](const AActor* Actor)
	{
		return !Actor || !HeldWorld(Actor->GetWorld()) || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor);
	});
	return Selected;
}

// SelectNone's BSP surface deselection, in the editor world's levels this caller may reach (each by its own map): a
// surface is deselected by modifying its level's model, so another team's level is left as it is.
static void DeselectReachableSurfaces()
{
	UWorld* World = GetEditorWorldUnheld();
	if (!World || !McpCapabilityPrincipal::ActiveRequestPermitsObject(World))
	{
		return;
	}
	for (ULevel* Level : World->GetLevels())
	{
		if (!Level || !Level->Model || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Level))
		{
			continue;
		}
		UModel& Model = *Level->Model;
		for (int32 Index = 0; Index < Model.Surfs.Num(); ++Index)
		{
			if (Model.Surfs[Index].PolyFlags & PF_Selected)
			{
				Model.ModifySurf(Index, false);
				Model.Surfs[Index].PolyFlags &= ~PF_Selected;
			}
		}
	}
}

TArray<AActor*> DeselectReachableActors(bool bNoteSelectionChange, bool bDeselectBSPSurfs, bool bWarnAboutManyActors)
{
	TArray<AActor*> Kept;
	USelection* Selection = GEditor ? GEditor->GetSelectedActors() : nullptr;
	if (!Selection)
	{
		return Kept;
	}
	if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		GEditor->SelectNone(bNoteSelectionChange, bDeselectBSPSurfs, bWarnAboutManyActors);
		return Kept;
	}
	Selection->GetSelectedObjects<AActor>(Kept);
	Kept.RemoveAll([](const AActor* Actor) { return !Actor || McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor); });
	// Actors and components alike (a selected component takes a paste in place of the level), the editor told below.
	GEditor->SelectNone(false, false, bWarnAboutManyActors);
	for (AActor* Actor : Kept)
	{
		GEditor->SelectActor(Actor, true, false, true);
	}
	if (bDeselectBSPSurfs)
	{
		DeselectReachableSurfaces();
	}
	if (bNoteSelectionChange)
	{
		GEditor->NoteSelectionChange();
	}
	return Kept;
}

void SelectKeptActorsAgain(const TArray<AActor*>& Kept)
{
	for (AActor* Actor : Kept)
	{
		GEditor->SelectActor(Actor, true, false, true);
	}
	if (Kept.Num() > 0)
	{
		GEditor->NoteSelectionChange();
	}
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

FEditorEdit EditorEdit(bool bInLevel, const TCHAR* PlayMessage)
{
	FEditorEdit Edit;
	if (IsPlaySessionRunning())
	{
		Edit.Code = TEXT("PIE_ACTIVE");
		Edit.Message = PlayMessage;
	}
	else if (bInLevel)
	{
		Edit.World = GetEditorWorld();
		Edit.Code = Edit.World ? nullptr : TEXT("NO_WORLD");
		Edit.Message = Edit.World ? FString() : FString(TEXT("No editor world to work in."));
	}
	return Edit;
}
} // namespace McpHandlerUtils
