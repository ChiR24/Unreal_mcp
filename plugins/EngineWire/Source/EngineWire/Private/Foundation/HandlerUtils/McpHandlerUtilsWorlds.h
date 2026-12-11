#pragma once

#include "CoreMinimal.h"

class AActor;
class FLevelEditorViewportClient;
class FViewport;
class UWorld;
struct FWorldContext;

// The worlds a handler works in, as the caller of the request running now may see them. A caller held to path prefixes
// sees the level open in the editor, the game Play In Editor runs (judged by the map it was copied from), an actor
// selection or a level viewport only when that world's map lies inside its prefixes: the level is content too, and
// another team's open level is theirs. A world withheld reads as absent, as content outside the prefixes does for the
// shared resolvers, and is counted, so the reply funnel can say why (McpWriteBarrier). Any other caller, a call outside
// a request, and work the editor does by itself get every world as it is. Handlers reach the editor's worlds through
// these only (the plugin contract test holds the sources to that).
namespace McpHandlerUtils
{
// World as the active request's caller may use it: null when that caller is path-restricted and World's map lies
// outside its prefixes (an unsaved level, a preview or a transient world included), else World.
ENGINEWIRE_API UWorld* HeldWorld(UWorld* World);

// Whether the editor's own windows (their widgets, their text, a picture of them) are kept from the active request's
// caller: true, and counted, for a caller held to path prefixes, since they show every path's content (the Content
// Browser, the Outliner, the level's tab, an asset editor's title).
ENGINEWIRE_API bool EditorWindowsWithheld();

// What a reply says when it was refused for it (the editor's windows, or a level outside the caller's paths).
ENGINEWIRE_API extern const TCHAR* const WithheldEditorMessage;

// How many worlds, or reads of the editor's windows, have been withheld since the editor started; a request's watch
// compares it before and after.
ENGINEWIRE_API uint32 WorldsWithheld();

// The editor world (not PIE); null without an editor.
ENGINEWIRE_API UWorld* GetEditorWorld();

// The editor world whoever asks, for the editor's own bookkeeping and safety checks (the write barrier, the change
// journal, the refusal to load a map over unsaved levels), which must see the level whoever's it is: never for what a
// reply reads. Its users are listed in path_gate_open_level_contracts.test.ts.
ENGINEWIRE_API UWorld* GetEditorWorldUnheld();

// The Play In Editor world while a session runs; null without one.
ENGINEWIRE_API UWorld* GetPlayWorld();

// Whether a Play In Editor session runs, whoever may see its world: an edit the engine cannot take mid-play is refused
// for every caller alike. Reach the world itself through GetPlayWorld.
ENGINEWIRE_API bool IsPlaySessionRunning();

// The Play In Editor world while a session runs, else the editor world; null without an editor.
ENGINEWIRE_API UWorld* GetPlayOrEditorWorld();

// The engine's world contexts (editor, Play In Editor, game, preview), those whose world is withheld left out.
ENGINEWIRE_API TArray<const FWorldContext*> GetEngineWorldContexts();

// The editor world's actors as UEditorActorSubsystem::GetAllLevelActors lists them (no templates, no transient actors,
// none while Play In Editor runs); none when the editor world is withheld.
ENGINEWIRE_API TArray<AActor*> GetAllLevelActors();

// The actors selected in the editor, those in a withheld world left out.
ENGINEWIRE_API TArray<AActor*> GetSelectedActors();

// The level viewport the user edits in (GCurrentLevelEditingViewportClient), or the last one a key went to first when
// bLastKeyFirst; null when there is none or the world it draws is withheld.
ENGINEWIRE_API FLevelEditorViewportClient* GetLevelEditingViewportClient(bool bLastKeyFirst = false);

// Every level viewport, those that draw a withheld world left out.
ENGINEWIRE_API TArray<FLevelEditorViewportClient*> GetLevelViewportClients();

// The viewport the editor last drew into (UEditorEngine::GetActiveViewport); null when the world it draws is withheld.
ENGINEWIRE_API FViewport* GetActiveViewport();

// The viewport Play In Editor draws the game into; null without a session or when its world is withheld.
ENGINEWIRE_API FViewport* GetPlayViewport();
} // namespace McpHandlerUtils
