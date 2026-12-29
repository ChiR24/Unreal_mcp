// Copyright (c) 2025 EngineWire Contributors
//
// Which Play session this server started, and the call that started it. Each session started here is noted with the
// call that started it: what it is, its request (the task id of a call answered with a task), the app that sent it and
// when. WhosePlay turns that into the sentence a call refused because Play runs (EDITOR_STATE_MISMATCH) ends with, so
// an app whose own play tests still run (answered with a task) knows the Play is its own and how to wait for it.

#include "Domains/Play/McpPlaySession.h"

#include "Core/Security/McpPrequeueGate.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameModeBase.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeLock.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace McpPlaySession
{
namespace PlayOwnerParts // named: a unity blob merges files, and anonymous helper names collide
{
// The session's game instance, not its world: a level change inside the session (a restart, an OpenLevel) makes a new
// world, while the game instance lives from Play's start to its end.
TWeakObjectPtr<UGameInstance> GStarted;

// Set on the game thread when a Play starts here, cleared when that Play has ended (ShutdownPIE: the play world is gone
// by then). The gate reads it from the transport's thread, so it never follows the play world: while Play runs and this
// is set, the running Play is the one started here (the editor runs one Play at a time).
struct FStartedBy
{
    FString RequestId;
    FString What;
    FString App;
    FString Client; // which of the app's sessions
    FDateTime Utc;
};
FCriticalSection GStartedByMutex;
FStartedBy GStartedBy;
FDelegateHandle GClearOnShutdown;
// The editor's last word on a Play session: once it has finished shutting down (ShutdownPIE), or where the editor has no
// such event, once it ends (EndPIE).
FEditorDelegates::FOnPIEEvent& PlayEndedEvent()
{
#if MCP_HAS_EDITOR_SHUTDOWN_PIE
    return FEditorDelegates::ShutdownPIE;
#else
    return FEditorDelegates::EndPIE;
#endif
}

// A Play a call began goes on whatever the editor's own windows do: a notification held a film's pictures, and a level full of
// new materials stood still until its shaders were built. The user's own keeps the editor's way.
void GoOn(bool bOn)
{
    static bool bGoesOn = false;
    if (bGoesOn != bOn)
    {
        bGoesOn = bOn;
        KeepGameGoingForMcp(bOn);
    }
}

void ForgetStartedBy()
{
    GoOn(false);
    FScopeLock Lock(&GStartedByMutex);
    GStartedBy = FStartedBy();
}

// By started the Play that runs or is starting: said to refused calls from now until it has ended.
void HoldStartedBy(FStartedBy By)
{
    if (!GClearOnShutdown.IsValid())
    {
        GClearOnShutdown = PlayEndedEvent().AddLambda([](const bool)
        {
            PlayEndedEvent().Remove(GClearOnShutdown);
            GClearOnShutdown.Reset();
            ForgetStartedBy();
        });
    }
    GoOn(true);
    By.Utc = FDateTime::UtcNow();
    FScopeLock Lock(&GStartedByMutex);
    GStartedBy = MoveTemp(By);
}

// With a loaded Blueprint that does not compile the editor asks "Are you sure you want to Play in Editor?", and that dialog
// holds every call until someone clicks. A session a call asked for goes on, by the engine's own switch for a run nobody
// watches, and its answer names the Blueprints (BrokenBlueprints). On only while that session starts: the user's own Play asks.
TOptional<TGuardValue<bool>> GAsksNobody;
FDelegateHandle GStartBegins, GStartDone, GStartEnded, GStartCancelled;

// The editor takes the question left out for a yes, and asks no more about a Blueprint it was told yes for until that one
// compiles again. So each gets its question back once the session has started, but for those the user had said yes to.
TArray<TWeakObjectPtr<UBlueprint>> GAccepted;

TArray<TWeakObjectPtr<UBlueprint>> AskedNoMore()
{
    TArray<TWeakObjectPtr<UBlueprint>> Found;
    for (TObjectIterator<UBlueprint> It; It; ++It)
    {
        if (IsValid(*It) && It->Status == BS_Error && !It->bDisplayCompilePIEWarning)
        {
            Found.Add(*It);
        }
    }
    return Found;
}

void StartIsOver()
{
    if (GAsksNobody.IsSet()) // else it was cancelled before it began
    {
        for (const TWeakObjectPtr<UBlueprint>& Each : AskedNoMore())
        {
            Each->bDisplayCompilePIEWarning = !GAccepted.Contains(Each);
        }
        GAsksNobody.Reset();
    }
    GAccepted.Reset();
    FEditorDelegates::PreBeginPIE.Remove(GStartBegins);
    FEditorDelegates::PostPIEStarted.Remove(GStartDone);
    FEditorDelegates::EndPIE.Remove(GStartEnded);
    FEditorDelegates::CancelPIE.Remove(GStartCancelled);
    GStartBegins.Reset();
}
TWeakObjectPtr<UClass> GNextGameMode;
} // namespace PlayOwnerParts

void UseGameMode(UClass* GameMode)
{
    PlayOwnerParts::GNextGameMode = GameMode;
}

void RequestSession(FRequestPlaySessionParams Params)
{
    using namespace PlayOwnerParts;
    Params.GameModeOverride = GNextGameMode.Get();
    GNextGameMode.Reset();
    if (!GStartBegins.IsValid())
    {
        // Whose it is from its first moment on: a big level takes seconds to begin play, its call notes it only then
        // (NoteStarted), and a call refused in between was told that the user had started it.
        const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
        FStartedBy By;
        By.What = TEXT("a call");
        By.App = Caller ? McpCapabilityPrincipal::CallOwner(*Caller) : FString();
        By.Client = Caller ? Caller->Client : FString();
        GStartBegins = FEditorDelegates::PreBeginPIE.AddLambda([By](bool)
        {
            GAccepted = AskedNoMore();
            GAsksNobody.Emplace(GIsRunningUnattendedScript, true);
            HoldStartedBy(By);
        });
        GStartDone = FEditorDelegates::PostPIEStarted.AddLambda([](bool) { StartIsOver(); });
        GStartEnded = FEditorDelegates::EndPIE.AddLambda([](bool) { StartIsOver(); });
        GStartCancelled = FEditorDelegates::CancelPIE.AddLambda([] { StartIsOver(); ForgetStartedBy(); });
    }
    GEditor->RequestPlaySession(Params);
}

FString BrokenBlueprints()
{
    TArray<FString> Broken;
    for (TObjectIterator<UBlueprint> It; It; ++It)
    {
        const UPackage* Package = IsValid(*It) && It->Status == BS_Error ? It->GetPackage() : nullptr;
        if (Package && !Package->HasAnyPackageFlags(PKG_ForDiffing) && McpHandlerUtils::HeldPackage(Package->GetName()))
        {
            Broken.Add(Package->GetName());
        }
    }
    Broken.Sort();
    const int32 All = Broken.Num();
    Broken.SetNum(FMath::Min(All, 6));
    return All == 0 ? FString() : FString::Printf(TEXT("%d loaded Blueprint(s) do not compile, so Play runs without what is broken in them: "
        "%s%s. manage_blueprint compile lists a Blueprint's errors."), All, *FString::Join(Broken, TEXT(", ")), All > Broken.Num() ? TEXT(", ...") : TEXT(""));
}

void NoteStarted(UWorld* PlayWorld, const FString& RequestId, const TCHAR* What)
{
    using namespace PlayOwnerParts;
    UGameInstance* Instance = PlayWorld ? PlayWorld->GetGameInstance() : nullptr;
    GStarted = Instance;
    if (!Instance)
    {
        return;
    }
    FStartedBy By;
    By.RequestId = RequestId;
    By.What = What ? What : TEXT("a call");
    FMcpCapabilityPrincipal Principal;
    if (!RequestId.IsEmpty() && McpPrequeueGate::FindRequestPrincipal(RequestId, Principal))
    {
        By.App = McpCapabilityPrincipal::CallOwner(Principal);
        By.Client = Principal.Client;
    }
    HoldStartedBy(MoveTemp(By));
}

bool StartedByMcp(const UWorld* PlayWorld)
{
    return PlayWorld && PlayWorld->GetGameInstance() && PlayOwnerParts::GStarted.Get() == PlayWorld->GetGameInstance();
}

bool RunsForCall()
{
    FScopeLock Lock(&PlayOwnerParts::GStartedByMutex);
    return !PlayOwnerParts::GStartedBy.What.IsEmpty() && McpHandlerUtils::IsPlaySessionRunning();
}

bool UserPlays()
{
    const bool bTouched = FApp::HasFocus() && FSlateApplication::IsInitialized() &&
        FSlateApplication::Get().GetCurrentTime() - FSlateApplication::Get().GetLastUserInteractionTime() < 5.0;
    return McpHandlerUtils::IsPlaySessionRunning() && (bTouched || !RunsForCall());
}

// Reads beside somebody's Play held it for up to a second each, and nobody told their caller.
FString HeldThePlayer(double Seconds)
{
    return Seconds < 0.1 || !UserPlays() ? FString()
        : FString::Printf(TEXT("The user may be playing, and this call held their game for %.1f s, a freeze to them. Send what can wait "
            "with options.afterPlay, or once Play has ended."), Seconds);
}

bool StartedByRequest(const FString& RequestId)
{
    FScopeLock Lock(&PlayOwnerParts::GStartedByMutex);
    const FString& By = PlayOwnerParts::GStartedBy.RequestId;
    return !RequestId.IsEmpty() && (By == RequestId || By.StartsWith(RequestId + TEXT("#step"), ESearchCase::CaseSensitive));
}

int32 IsCallersPlay(const FString& App, const FString& Client, const FString& Caller, const FString& CallerClient)
{
    if (App.IsEmpty() || !App.Equals(Caller, ESearchCase::CaseSensitive))
    {
        return 0;
    }
    return Client.IsEmpty() || CallerClient.IsEmpty() ? -1 : Client.Equals(CallerClient, ESearchCase::CaseSensitive) ? 1 : 0;
}

FString WhosePlay()
{
    const FMcpCapabilityPrincipal* const Asks = McpCapabilityPrincipal::ActiveRequestPrincipal();
    return !McpHandlerUtils::IsPlaySessionRunning() ? FString() : WhosePlay(Asks ? McpCapabilityPrincipal::CallOwner(*Asks) : FString(), Asks ? Asks->Client : FString());
}

FString TheirPlay()
{
    if (!McpHandlerUtils::IsPlaySessionRunning())
    {
        return FString();
    }
    const FMcpCapabilityPrincipal* Principal = McpCapabilityPrincipal::ActiveRequestPrincipal();
    const FString Caller = Principal ? McpCapabilityPrincipal::CallOwner(*Principal) : FString();
    const FString Client = Principal ? Principal->Client : FString();
    {
        FScopeLock Lock(&PlayOwnerParts::GStartedByMutex);
        const PlayOwnerParts::FStartedBy& By = PlayOwnerParts::GStartedBy;
        if (!By.What.IsEmpty() && (By.App.IsEmpty() || IsCallersPlay(By.App, By.Client, Caller, Client) != 0))
        {
            return FString();
        }
    }
    return WhosePlay(Caller, Client);
}

FString RefuseSecondPlay(const TCHAR* Asks)
{
    const FString Theirs = TheirPlay();
    return Theirs.IsEmpty() ? Theirs
        : Theirs + FString::Printf(TEXT(" Another cannot begin beside it: sent with options.afterPlay true, this call (or the whole run_script it "
            "is in) waits until it has ended. Asked to look at the running game or to drive it, go on without %s."), Asks);
}

FString WhosePlay(const FString& Caller, const FString& Client)
{
    using namespace PlayOwnerParts;
    FStartedBy By;
    {
        FScopeLock Lock(&GStartedByMutex);
        By = GStartedBy;
    }
    if (By.What.IsEmpty())
    {
        return TEXT("This Play was started in the editor, not through EngineWire: the user may be playing it, so it is theirs to stop.");
    }
    const int32 Whose = IsCallersPlay(By.App, By.Client, Caller, Client);
    const bool bYours = Whose > 0;
    const FString Who = bYours ? FString(TEXT("you")) : Whose < 0 ? FString(TEXT("a call with your token, from this session or another"))
        : By.App.IsEmpty() ? FString(TEXT("an app")) : By.App.Equals(Caller, ESearchCase::CaseSensitive)
        ? FString::Printf(TEXT("another session of your app (%s)"), *By.Client) : FString::Printf(TEXT("another app (%s)"), *By.App);
    const FString Since = By.Utc.ToString(TEXT("%H:%M:%S UTC"));
    // The gate keeps a request's principal until its reply: found, the call that started this Play is still running.
    FMcpCapabilityPrincipal StillRunning;
    if (!By.RequestId.IsEmpty() && McpPrequeueGate::FindRequestPrincipal(By.RequestId, StillRunning))
    {
        return FString::Printf(TEXT("This Play belongs to %s, sent by %s and still running (Play since %s; task %s); it ends Play itself, "
            "and a play test run starts one Play for each test. %s"), *By.What, *Who, *Since, *By.RequestId, bYours
            ? *FString::Printf(TEXT("Call again once it has answered (answered with a task, manage_tools get_task_result taskId %s says when it is done)."), *By.RequestId)
            : TEXT("Call again once it has finished."));
    }
    return FString::Printf(TEXT("This Play was started by %s with %s at %s and is still running: %s"), *Who, *By.What, *Since,
        bYours ? TEXT("control_editor stop ends it.") : Whose < 0 ? TEXT("control_editor stop ends it if it is yours; if not, call again once it has ended.")
        : TEXT("it is theirs to stop, call again once it has ended."));
}
} // namespace McpPlaySession
