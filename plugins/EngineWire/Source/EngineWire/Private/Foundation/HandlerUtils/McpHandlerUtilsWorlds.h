#pragma once

#include "CoreMinimal.h"

class AActor;
class FLevelEditorViewportClient;
class FViewport;
class UWorld;
struct FWorldContext;

// The worlds a handler works in, as the caller of the request running now may see them. A caller held to path prefixes
// sees the level open in the editor, the game Play In Editor runs (judged by the map it was copied from) or a level
// viewport only when that world's map lies inside its prefixes, and an actor only when its own level's map does too: the
// level is content, and another team's open level, streamed sublevel or Level Instance is theirs. A world withheld reads
// as absent, as content outside the prefixes does for the shared resolvers; the level open in the editor and a game
// copied from one are also counted, so the reply funnel can say why (McpWriteBarrier). Any other caller, a call outside
// a request, and work the editor does by itself get every world as it is. Handlers reach the editor's worlds through
// these only (the plugin contract test holds the sources to that).
namespace McpHandlerUtils
{
// World as the active request's caller may use it: null when that caller is path-restricted and World's map lies
// outside its prefixes (an unsaved level, a preview or a transient world included), else World. Only a level withheld
// (an editor, Play In Editor or game world) is counted: a preview (an asset editor's, the Blueprint editor's, a
// thumbnail's) lives in /Engine/Transient whoever's asset it shows, and is withheld without a word, as other content is.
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

// Whether World holds a loaded level this caller may not reach (another team's, streamed in). A handler that goes over a
// world's actors passes over that level's, and its reply says so (leftOut: LeftOutMessage) with no name or count of them.
ENGINEWIRE_API bool HasLevelOutsideCaller(const UWorld* World);
ENGINEWIRE_API extern const TCHAR* const LeftOutMessage;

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

// Whether Object is the running game's: of its level, or of its game instance, which owns every widget on screen and lies
// with them in the transient package. Undo must hold none of it. As Play ends the engine empties a history that holds an
// object of a Play package, but these it misses, and then it ends the editor over the game still referred to.
ENGINEWIRE_API bool IsOfRunningGame(const UObject* Object);

// The Play In Editor world while a session runs, else the editor world; null without an editor.
ENGINEWIRE_API UWorld* GetPlayOrEditorWorld();

// The engine's world contexts (editor, Play In Editor, game, preview), those whose world is withheld left out.
ENGINEWIRE_API TArray<const FWorldContext*> GetEngineWorldContexts();

// The editor world's actors this caller may see, as UEditorActorSubsystem::GetAllLevelActors lists them (no templates,
// no transient actors, none while Play In Editor runs): none when the editor world is withheld, and each judged by its
// own level, so another team's sublevel or Level Instance in the caller's level is left out.
ENGINEWIRE_API TArray<AActor*> GetAllLevelActors();

// Every actor GetAllLevelActors would list whoever's level it lies in, the editor world withheld or not, for a safety
// check that must count them all (sky lights, whose light adds up): never for what a reply names. Its users are listed
// in path_gate_open_level_contracts.test.ts.
ENGINEWIRE_API TArray<AActor*> GetAllLevelActorsUnheld();

// The actors selected in the editor that this caller may see: those in a withheld world left out (counted), and each
// judged by its own level.
ENGINEWIRE_API TArray<AActor*> GetSelectedActors();

// Clears the editor's selection as GEditor->SelectNone(bNoteSelectionChange, bDeselectBSPSurfs, bWarnAboutManyActors)
// does, as far as this caller may reach, and returns the actors it kept selected. A caller held to no paths gets
// SelectNone itself and keeps none. For one held to paths another team's actors (by their own level) stay selected,
// since its selection is not this call's to clear; components are deselected, BSP surfaces (with bDeselectBSPSurfs)
// only in the editor world's levels it may reach, as deselecting a surface modifies its level's model, and the editor
// is told of the change once all of that is done (with bNoteSelectionChange).
ENGINEWIRE_API TArray<AActor*> DeselectReachableActors(bool bNoteSelectionChange, bool bDeselectBSPSurfs,
	bool bWarnAboutManyActors = true);

// Selects Kept again (what DeselectReachableActors kept) after an engine call that cleared the selection itself (a
// paste makes what it pasted the selection), and tells the editor when there were any.
ENGINEWIRE_API void SelectKeptActorsAgain(const TArray<AActor*>& Kept);

// The level viewport the user edits in (GCurrentLevelEditingViewportClient), or the last one a key went to first when
// bLastKeyFirst; null when there is none or the world it draws is withheld.
ENGINEWIRE_API FLevelEditorViewportClient* GetLevelEditingViewportClient(bool bLastKeyFirst = false);

// Every level viewport, those that draw a withheld world left out.
ENGINEWIRE_API TArray<FLevelEditorViewportClient*> GetLevelViewportClients();

// The viewport the editor last drew into (UEditorEngine::GetActiveViewport); null when the world it draws is withheld.
ENGINEWIRE_API FViewport* GetActiveViewport();

// The viewport Play In Editor draws the game into; null without a session or when its world is withheld.
ENGINEWIRE_API FViewport* GetPlayViewport();

// Whether an editor window opened here (an asset editor, Sequencer, a tab) can close again. In an editor that never
// renders (-nullrhi) every window Slate makes is the engine's generic one, and closing a docked window asks it for its
// restored size, which ends the process on an engine without MCP_HAS_HEADLESS_WINDOW_CLOSE. There EngineWire opens none:
// closing it (close_asset, close_tab, a delete, a rename, the editor's own exit) would end the editor.
ENGINEWIRE_API bool CanOpenEditorWindows();

// What a refusal says where CanOpenEditorWindows is false (code NO_RENDERER).
inline constexpr const TCHAR* EditorWindowsRefused = TEXT("This editor does not render (-nullrhi), and on this engine an "
	"editor window closing there ends the editor: none is opened. Run it in an editor that renders.");

// An edit made in the editor as it may run now (EditorEdit): Code null when it may, World then the editor world for an
// edit in the level, null for one that only makes assets; else Code and Message say why not.
struct FEditorEdit
{
	UWorld* World = nullptr;
	const TCHAR* Code = nullptr;
	FString Message;
};

// Whether an edit made in the editor may run now. Not while Play runs: PIE_ACTIVE with PlayMessage, for every caller
// alike, since the engine cannot take the edit mid-play. And, for an edit in the level (bInLevel: it places or changes
// actors), not without an editor world for this caller: NO_WORLD, none being open or the one open withheld, which the
// reply funnel then says as a path refusal. Only an edit in the level asks for the world, so an edit that only makes
// assets is neither refused nor told about another team's level.
ENGINEWIRE_API FEditorEdit EditorEdit(bool bInLevel, const TCHAR* PlayMessage);
} // namespace McpHandlerUtils
