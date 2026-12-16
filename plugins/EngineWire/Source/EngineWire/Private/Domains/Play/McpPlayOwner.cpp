// Copyright (c) 2025 EngineWire Contributors
//
// Which Play session this server started, and the call that started it. Each session started here is noted with the
// call that started it: what it is, its request (the task id of a call answered with a task), the app that sent it and
// when. WhosePlay turns that into the sentence a call refused because Play runs (EDITOR_STATE_MISMATCH) ends with, so
// an app whose own play tests still run (answered with a task) knows the Play is its own and how to wait for it.

#include "Domains/Play/McpPlaySession.h"

#include "Core/Security/McpPrequeueGate.h"
#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeLock.h"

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
} // namespace PlayOwnerParts

void NoteStarted(UWorld* PlayWorld, const FString& RequestId, const TCHAR* What)
{
    using namespace PlayOwnerParts;
    UGameInstance* Instance = PlayWorld ? PlayWorld->GetGameInstance() : nullptr;
    GStarted = Instance;
    if (!Instance)
    {
        return;
    }
    if (!GClearOnShutdown.IsValid())
    {
        GClearOnShutdown = PlayEndedEvent().AddLambda([](const bool)
        {
            PlayEndedEvent().Remove(GClearOnShutdown);
            GClearOnShutdown.Reset();
            FScopeLock Lock(&GStartedByMutex);
            GStartedBy = FStartedBy();
        });
    }
    FStartedBy By;
    By.RequestId = RequestId;
    By.What = What ? What : TEXT("a call");
    By.Utc = FDateTime::UtcNow();
    FMcpCapabilityPrincipal Principal;
    if (!RequestId.IsEmpty() && McpPrequeueGate::FindRequestPrincipal(RequestId, Principal))
    {
        By.App = McpCapabilityPrincipal::CallOwner(Principal);
    }
    FScopeLock Lock(&GStartedByMutex);
    GStartedBy = MoveTemp(By);
}

bool StartedByMcp(const UWorld* PlayWorld)
{
    return PlayWorld && PlayWorld->GetGameInstance() && PlayOwnerParts::GStarted.Get() == PlayWorld->GetGameInstance();
}

FString WhosePlay(const FString& Caller)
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
    const bool bYours = !By.App.IsEmpty() && By.App.Equals(Caller, ESearchCase::CaseSensitive);
    const FString Who = bYours ? FString(TEXT("you")) : By.App.IsEmpty() ? FString(TEXT("an app")) : FString::Printf(TEXT("another app (%s)"), *By.App);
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
    return FString::Printf(TEXT("This Play was started by %s with %s at %s and is still running: control_editor stop ends it."),
        *Who, *By.What, *Since);
}
} // namespace McpPlaySession
