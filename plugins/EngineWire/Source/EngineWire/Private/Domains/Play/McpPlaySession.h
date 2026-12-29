#pragma once

#include "CoreMinimal.h"

class APawn;
class FJsonObject;
class ULevelEditorPlaySettings;
class UPackage;
class UWorld;
struct FRequestPlaySessionParams;
namespace McpPratt
{
struct FNode;
}

// Which Play session this server started (control_editor play notes it once play has begun): what drives the running
// game refuses a session the user started, since they may be playing it. Kept by the session's game instance, so a
// level change inside the session still counts; weak, so a session that ended matches nothing.
namespace McpPlaySession
{
// GEditor->RequestPlaySession for a call: its start asks nobody (GAsksNobody in McpPlayOwner.cpp).
void RequestSession(FRequestPlaySessionParams Params);
// The Play requested next runs GameMode instead of its level's (null: the level's own); the level itself is not touched.
void UseGameMode(UClass* GameMode);
// Ask for a Play In Editor session in the first level viewport, as control_editor play does. It begins on a later
// editor tick: wait for GEditor->PlayWorld to have begun play.
ENGINEWIRE_API void RequestPlay();
// RequestPlay, or with WindowSize ("WxH", 64 to 7680 a side) in a window of its own at that size: a game drawn and
// pictured at the resolution it ships at rather than the level viewport's. False with OutError for a malformed size.
// FilmFps above 0 plays it for a video (FilmNextPlay).
bool RequestPlayInWindow(const FString& WindowSize, FString& OutError, double FilmFps = 0.0);
// McpPlayWidgets.cpp. Sets that window so that the game's picture is just WindowSize: empty when it is, else what it is now,
// to be asked again a frame later.
FString FitWindow();
// McpPlayFilm.cpp. The Play about to be requested with Settings is filmed at Fps pictures a second: every drawn frame moves
// the game on by one picture and its sound is computed for just that time, unheard, until the Play ends. FilmFrameRate is
// that Fps while such a Play runs or is about to begin, else 0; FilmHasSound whether it has a sound to record (an editor
// started with -nosound has none).
void FilmNextPlay(double Fps, ULevelEditorPlaySettings& Settings);
double FilmFrameRate();
bool FilmHasSound();
// The filmFrameRate of a play call (0 when it sends none), or why it cannot be had; and what its answer says of it.
FString ReadFilm(const FJsonObject& Payload, double& OutFps, FString& OutCode);
void NoteFilm(const TSharedPtr<FJsonObject>& Answer);
// Every frame advances the game by DeltaTime from now on, whatever it took, until the Play ends or is called off; 0 lets the
// game follow real time again.
void HoldFixedStep(double DeltaTime);
// RequestPlay networked in this process: NetMode "listen_server" (the editor's world serves and plays) or "client" (a
// dedicated server runs behind the clients), with Clients players. The editor's own Play settings are left as they are.
// bSeparateProcesses: each other player is a game process of its own, joined over the network (listen_server).
ENGINEWIRE_API void RequestNetworkedPlay(const FString& NetMode, int32 Clients, bool bSeparateProcesses = false);
// What a play session with other processes needs saved first, as they load it from disk: unsavedPackages (at most
// 20) and unsavedCount, or null when everything is saved. Engine content is not listed: it is never saved.
TSharedPtr<FJsonObject> UnsavedForSeparateProcesses();
// Dirty packages of engine content (McpSafeOperations::IsEngineContentPackage), which save_all never writes.
TArray<UPackage*> DirtyEngineContent();
// The names of DirtyEngineContent, which RequestNetworkedPlay leaves out of the save before another process starts.
TArray<FString> DirtyEngineContentNames();
// Names those packages on a play answer (engineContentNotSaved) with a warning that the other processes load them as
// they are on disk; nothing when Names is empty.
void NoteEngineContentNotSaved(const TSharedPtr<FJsonObject>& Answer, const TArray<FString>& Names);
// While on, the widgets of a Play a call started tick in a minimized or hidden window too, which Slate leaves out, and in an
// editor that draws nothing (McpPlayWidgets.cpp).
void WatchWidgets(bool bWatch);
// While widgets are watched, as Play ends: empties an undo history that holds an object of the game the engine does not see
// there (McpHandlerUtils::IsOfRunningGame), as it does with those it sees. True when it did.
bool ForgetGameInUndo();
// Before UE 5.1, warns on a play answer when the editor window is minimized: the game then runs at 3 fps.
void NoteMinimizedEditor(const TSharedPtr<FJsonObject>& Answer);
// The warning for the answer of a call that started Play: the loaded Blueprints that do not compile (at most 6), which the editor
// names in the dialog RequestSession leaves out; empty when all do. Asked inside the request's brackets (RunLatentReply): only
// there does it know what its caller may be told of.
FString BrokenBlueprints();
// Players on Server joined from elsewhere (another process) that have a pawn.
ENGINEWIRE_API int32 RemotePlayers(const UWorld& Server);
// The running session's worlds that are network clients, and whether every one has begun play with a player.
ENGINEWIRE_API TArray<UWorld*> ClientWorlds();
// Notes PlayWorld's session as started here, by the call RequestId (its task id when it was answered with a task) for What
// ("control_editor play"), so a call refused while it runs is told whose it is (WhosePlay).
ENGINEWIRE_API void NoteStarted(UWorld* PlayWorld, const FString& RequestId = FString(), const TCHAR* What = nullptr);
// Whether a Play runs that a call started (or is starting). Any thread.
bool RunsForCall();
// Whether somebody plays the running Play: one no call started, or any while the editor is in front and was just touched (a
// session started one at the level the user had asked for, and they took it over). Game thread.
bool UserPlays();
// The warning for a call that held such a Play for Seconds: to them a frame of a tenth of a second is a freeze. Empty for a
// shorter one and when no such Play runs. Game thread.
FString HeldThePlayer(double Seconds);
// Whether the running Play was started by the request RequestId, or by a step of the script it runs ("<id>#stepN"). Any thread.
bool StartedByRequest(const FString& RequestId);
// options.afterPlay: the queued call RequestId waits while Play runs and is served before the others once it has ended, so the
// next Play somebody asks for does not come first (McpPlayAfter.cpp); bWait false once it is served. Any thread.
void RunAfterPlay(const FString& RequestId, bool bWait = true);
bool RunsAfterPlay(const FString& RequestId);
// Whether those calls wait on: while Play runs, and for some seconds after one that no call started. Game thread.
bool PlayHolds();
// Whether a Play that no call started was there within those seconds. Any thread.
bool TheirsJustEnded();
// A queued call, as ServableNow judges it: its request, and whether it runs a script or starts Play.
struct FQueuedCall
{
    FString RequestId;
    bool bScript = false;
    bool bStartsPlay = false;
};
// Which of the queued calls, by index, may be served now: while Play runs all but those that wait for its end, after it these
// alone, and all when none waits. One script at a time (bScriptRuns: one waits on a step that answers later): the next waits
// for it in the queue, where it was refused (RESTORE_POINT_OPEN), and so do a Play, which would stop it at its next step, and
// every call that waits for the end of Play, which keep the order they were sent in.
TArray<int32> ServableNow(const TArray<FQueuedCall>& Calls, bool bPlaying, bool bScriptRuns);
// For a call refused while Play runs: whose the running Play is and how it ends, a sentence. Caller is the refused call's
// owner (McpCapabilityPrincipal::CallOwner) and Client its session (FMcpCapabilityPrincipal::Client). Any thread.
FString WhosePlay(const FString& Caller, const FString& Client);
// The same for the call being served; empty when no Play runs.
FString WhosePlay();
// Who a Play started by Client of App is to that caller: 1 itself, 0 somebody else, -1 for the same app when either gave
// no word for its session, so it stays open. Several sessions of an app share one token, and each read "started by you".
int32 IsCallersPlay(const FString& App, const FString& Client, const FString& Caller, const FString& CallerClient);
// WhosePlay for the call being served, while a Play runs that is the user's own or another caller's; empty when none runs, and when
// the running one is, or may be, the caller's own.
FString TheirPlay();
// The refusal of a second Play beside that one. Asks is what asks for it: without that the call goes on.
FString RefuseSecondPlay(const TCHAR* Asks = TEXT("this call"));
// The editor's pause as a call holds it: on, or lifted for one frame. The player's input waits through it, so a key pressed
// between two steps is new to the next one, and one held across them stays held (McpPausedInput.cpp).
void PauseByCall(UWorld& World);
void StepByCall(UWorld& World);
// The same for a key sent while World is paused, by whom ever. StopWaitingInput ends it now; resuming ends it by itself.
void KeepInputWaiting(UWorld& World);
void StopWaitingInput();
/** Notes, from now on, when each Play session begins (FEditorDelegates::PreBeginPIE); UnwatchSessions stops. */
void WatchSessions();
void UnwatchSessions();
/** The log clock (FMcpLogHistory::Now) when the running Play session began, before any of its actors began play; a
 *  negative number when no Play session began since WatchSessions. */
double PlayLogSince();
ENGINEWIRE_API bool StartedByMcp(const UWorld* PlayWorld);
// The pawn Name names in World (label, name or path), else the first player's pawn; null when there is none.
APawn* ResolvePawn(UWorld* World, const FString& Name);
// The NO_PAWN refusal of what drives a pawn: ResolvePawn found none, or one no controller drives.
inline const TCHAR* const NoPawnMessage = TEXT("No controlled pawn to drive: the player has none, or actorName names no pawn with a controller.");
// Each text of the string array Field, an assertion in execute's expect language, parsed into Roots beside its text in
// Texts; false with OutError naming Field at the first that does not parse or past the sixteenth.
bool ParseAssertions(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, TArray<TSharedPtr<McpPratt::FNode>>& Roots,
                     TArray<FString>& Texts, FString& OutError);
}
