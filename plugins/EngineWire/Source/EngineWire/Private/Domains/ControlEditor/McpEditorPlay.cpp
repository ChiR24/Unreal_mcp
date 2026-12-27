#include "Domains/ControlEditor/McpEditorSupport.h"

#include "Domains/Log/McpLogHistory.h"
#include "Domains/Play/McpPlaySession.h"
#include "Foundation/Viewport/McpPictureQuality.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet/GameplayStatics.h"
#include "Algo/Count.h"

bool UEngineWireSubsystem::HandleControlEditorPlay(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  double FilmFps = 0.0;
  FString FilmCode;
  if (const FString Refused = McpPlaySession::ReadFilm(*Payload, FilmFps, FilmCode); !Refused.IsEmpty()) {
    SendAutomationError(Socket, RequestId, Refused, FilmCode);
    return true;
  }
  // "Already active" let a script that began with play go on in the game the user was in, and move them to another level.
  if (const FString Theirs = McpPlaySession::RefuseSecondPlay(); !Theirs.IsEmpty()) {
    SendAutomationError(Socket, RequestId, Theirs, TEXT("PIE_ACTIVE"));
    return true;
  }
  if (McpHandlerUtils::IsPlaySessionRunning()) {
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetBoolField(TEXT("alreadyPlaying"), true);
    if (Payload->HasField(TEXT("quality"))) {
      McpHandlerUtils::AppendWarning(Resp, TEXT("The Play that runs keeps the quality it began with: stop it and play again for another."));
    }
    SendAutomationResponse(Socket, RequestId, true, TEXT("Play session already active"), Resp, FString());
    return true;
  }

  // Networked Play in this process: a listen server (the editor's world serves and plays) or clients of a dedicated
  // server; the editor's own Play settings stay as they are.
  FString NetMode = TEXT("standalone");
  Payload->TryGetStringField(TEXT("netMode"), NetMode);
  const int32 Players = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("clients"), NetMode == TEXT("listen_server") ? 2 : 1)), 1, 4);
  if (NetMode != TEXT("standalone") && NetMode != TEXT("listen_server") && NetMode != TEXT("client")) {
    SendAutomationError(Socket, RequestId, TEXT("netMode is standalone, listen_server or client."), TEXT("INVALID_ARGUMENT"));
    return true;
  }
  if (NetMode == TEXT("standalone") && Players > 1) {
    SendAutomationError(Socket, RequestId, TEXT("clients needs netMode listen_server or client: a standalone Play has one player."), TEXT("INVALID_ARGUMENT"));
    return true;
  }
  // Other players in game processes of their own, joined over the network (a listen server only: the editor serves).
  const bool bSeparate = GetJsonBoolField(Payload, TEXT("separateProcesses"), false);
  if (bSeparate && NetMode != TEXT("listen_server")) {
    SendAutomationError(Socket, RequestId, TEXT("separateProcesses needs netMode listen_server: the editor serves, the other players run in processes of their own."), TEXT("INVALID_ARGUMENT"));
    return true;
  }
  // The engine asks in a dialog to save them first; unanswered here, Play was cancelled after a 180 s wait.
  if (const TSharedPtr<FJsonObject> Unsaved = bSeparate ? McpPlaySession::UnsavedForSeparateProcesses() : nullptr) {
    SendAutomationResponse(Socket, RequestId, false, TEXT("Players in processes of their own load the level and content from disk: save the unsaved packages first (manage_level save, control_editor save_all), then play."), Unsaved, TEXT("UNSAVED_CHANGES"));
    return true;
  }
  const int32 ClientsWanted = NetMode == TEXT("client") ? Players : (NetMode == TEXT("listen_server") ? Players - 1 : 0);
  const FString WindowSize = GetJsonStringField(Payload, TEXT("windowSize"));
  // Engine content changed in memory stays out of the engine's save before launch (it is never saved): named on the answer.
  const TArray<FString> EngineContentNotSaved = bSeparate ? McpPlaySession::DirtyEngineContentNames() : TArray<FString>();
  if (const FString Why = McpPictureQuality::TakeForPlay(Payload); !Why.IsEmpty()) {
    SendAutomationError(Socket, RequestId, Why, TEXT("INVALID_ARGUMENT"));
    return true;
  }
  if (NetMode == TEXT("standalone")) {
    FString PlayError;
    if (!McpPlaySession::RequestPlayInWindow(WindowSize, PlayError, FilmFps)) {
      McpPictureQuality::GiveBack(McpPictureQuality::Play);
      SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"), PlayError, nullptr);
      return true;
    }
  } else if (!WindowSize.IsEmpty()) {
    McpPictureQuality::GiveBack(McpPictureQuality::Play);
    SendAutomationError(Socket, RequestId, TEXT("windowSize plays one standalone session in a window of its own; networked Play (netMode) runs in the level viewport. Pass one or the other."), TEXT("INVALID_ARGUMENT"));
    return true;
  } else {
    McpPlaySession::RequestNetworkedPlay(NetMode, Players, bSeparate);
  }
  // The session only starts on a later editor tick, so answering here let the very next call
  // (set_game_speed, simulate_input) find no play world. Reply once it has begun play, and every client has joined.
  TWeakObjectPtr<UEngineWireSubsystem> WeakThis(this);
  // A game process of its own starts the engine before it joins: give it longer.
  const double WaitSeconds = bSeparate ? 180.0 : 30.0;
  const double Deadline = FPlatformTime::Seconds() + WaitSeconds;
  FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis, Socket, RequestId, Deadline, WaitSeconds, ClientsWanted, NetMode, bSeparate, EngineContentNotSaved, bOwnWindow = !WindowSize.IsEmpty(), Fits = 5](float) mutable {
    UWorld *World = McpHandlerUtils::GetPlayWorld();
    const TArray<UWorld *> Clients = McpPlaySession::ClientWorlds();
    const int32 Joined = bSeparate ? (World ? McpPlaySession::RemotePlayers(*World) : 0)
                                   : Algo::CountIf(Clients, [](const UWorld *Client) { return Client->HasBegunPlay() && Client->GetFirstPlayerController(); });
    const bool bStarted = World && World->HasBegunPlay() && Joined >= ClientsWanted;
    if (!WeakThis.IsValid() || (!bStarted && FPlatformTime::Seconds() < Deadline)) {
      return WeakThis.IsValid();
    }
    const FString Unfit = bStarted && bOwnWindow ? McpPlaySession::FitWindow() : FString();
    if (!Unfit.IsEmpty() && Fits-- > 0) {
      return true;
    }
    // Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal, change
    // watch, undo block, journal), which a reply sent straight from here would skip.
    WeakThis->RunLatentReply(RequestId, TEXT("control_editor play"), [Self = WeakThis.Get(), Socket, RequestId, WaitSeconds, ClientsWanted, NetMode, bSeparate, EngineContentNotSaved, WeakWorld = TWeakObjectPtr<UWorld>(World), Joined, bStarted, Unfit]() {
      UWorld *Started = WeakWorld.Get();
      // A reply deferred a tick (RunLatentReply inside another dispatch) asks again: the session may have ended meanwhile.
      const bool bRunning = bStarted && Started && McpHandlerUtils::GetPlayWorld() == Started;
      // What drives the running game (playtest) drives only a session started here: one the user started may be played.
      if (bRunning) { McpPlaySession::NoteStarted(Started, RequestId, TEXT("control_editor play")); }
      else { McpPictureQuality::GiveBack(McpPictureQuality::Play); }
      TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
      Resp->SetBoolField(TEXT("success"), bRunning);
      if (Started) { Resp->SetStringField(TEXT("pieWorld"), Started->GetOutermost()->GetName()); }
      Resp->SetStringField(TEXT("netMode"), NetMode);
      Resp->SetNumberField(TEXT("clientsJoined"), Joined);
      Resp->SetBoolField(TEXT("separateProcesses"), bSeparate);
      McpPlaySession::NoteEngineContentNotSaved(Resp, EngineContentNotSaved);
      if (bRunning) { McpPlaySession::NoteFilm(Resp); McpHandlerUtils::AppendWarning(Resp, Unfit); McpPlaySession::NoteMinimizedEditor(Resp); McpHandlerUtils::AppendWarning(Resp, McpPlaySession::BrokenBlueprints()); }
      const FString Failure = bStarted ? FString(TEXT("Play in Editor started but its session ended before the reply")) : FString::Printf(TEXT("Play in Editor was requested but within %.0f s %s"), WaitSeconds, Started && Started->HasBegunPlay() ? *FString::Printf(TEXT("only %d of %d clients joined"), Joined, ClientsWanted) : TEXT("no play world began"));
      Self->SendAutomationResponse(Socket, RequestId, bRunning, bRunning ? FString(TEXT("Play in Editor started")) : Failure, Resp,
          bRunning ? FString() : bStarted ? TEXT("PIE_NOT_RUNNING") : TEXT("PIE_START_TIMEOUT"));
    });
    return false;
  }), 0.0f);
  return true;
}

bool UEngineWireSubsystem::HandleControlEditorStop(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  if (!McpHandlerUtils::IsPlaySessionRunning()) {
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetBoolField(TEXT("alreadyStopped"), true);
    SendAutomationResponse(Socket, RequestId, true, TEXT("Play session not active"), Resp, FString());
    return true;
  }

  GEditor->RequestEndPlayMap();
  // The session ends on a later editor tick, seconds later in a minimized editor, so "stopped" came back while the
  // play world still ran and the next edit could land in it and be thrown away. Reply once it has gone.
  TWeakObjectPtr<UEngineWireSubsystem> WeakThis(this);
  const double Deadline = FPlatformTime::Seconds() + 20.0;
  FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis, Socket, RequestId, Deadline](float) {
    const bool bStopped = !McpHandlerUtils::IsPlaySessionRunning();
    if (!WeakThis.IsValid() || (!bStopped && FPlatformTime::Seconds() < Deadline)) {
      return WeakThis.IsValid();
    }
    // Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal, change
    // watch, undo block, journal), which a reply sent straight from here would skip.
    WeakThis->RunLatentReply(RequestId, TEXT("control_editor stop"), [Self = WeakThis.Get(), Socket, RequestId, bStopped]() {
      TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
      Resp->SetBoolField(TEXT("success"), bStopped);
      Self->SendAutomationResponse(Socket, RequestId, bStopped,
          bStopped ? TEXT("Play in Editor stopped") : TEXT("Play in Editor was asked to stop but still ran after 20 s"),
          Resp, bStopped ? FString() : TEXT("PIE_STOP_TIMEOUT"));
    });
    return false;
  }), 0.0f);
  return true;
}

// possess lives in Session/McpEditorEject.cpp, beside eject: one switch, two directions. set_game_speed is in Session/McpEditorGameSpeed.cpp.
bool UEngineWireSubsystem::HandleControlEditorPause(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  UWorld *Play = McpHandlerUtils::GetPlayWorld();
  if (!Play) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("NO_ACTIVE_SESSION"), TEXT("No active PIE session to pause"), nullptr);
    return true;
  }

  // A session already paused answered "paused" as if this call had paused it.
  const bool bWasPaused = Play->bDebugPauseExecution;
  McpPlaySession::PauseByCall(*Play);

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("state"), TEXT("paused"));
  Resp->SetBoolField(TEXT("alreadyPaused"), bWasPaused);

  SendAutomationResponse(Socket, RequestId, true,
                         bWasPaused ? TEXT("PIE was already paused; nothing changed") : TEXT("PIE session paused"), Resp, FString());
  return true;
}

bool UEngineWireSubsystem::HandleControlEditorResume(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  UWorld *Play = McpHandlerUtils::GetPlayWorld();
  if (!Play) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("NO_ACTIVE_SESSION"), TEXT("No active PIE session to resume"), nullptr);
    return true;
  }

  const AWorldSettings *Settings = Play->GetWorldSettings();
  // A session that was not paused answered "resumed" as if this call had resumed it.
  const bool bWasPaused = Play->bDebugPauseExecution || (Settings && Settings->GetPauserPlayerState());
  Play->bDebugPauseExecution = false;
  // The game can hold a pause of its own (SetGamePaused, from a pause menu or a title screen): the world then stays still
  // with the editor's pause off, and "resumed" was untrue. unpauseGame lifts it as the game's own unpause would, and so does a
  // call without it in a Play a call started: each of 187 in real scripts asked for it. A player's own game stays paused.
  if (Settings && Settings->GetPauserPlayerState() && GetJsonBoolField(Payload, TEXT("unpauseGame"), McpPlaySession::StartedByMcp(Play))) {
    UGameplayStatics::SetGamePaused(Play, false);
  }
  if (const APlayerState *Pauser = Settings ? Settings->GetPauserPlayerState() : nullptr) {
    TSharedPtr<FJsonObject> Paused = McpHandlerUtils::CreateResultObject();
    Paused->SetStringField(TEXT("pausedBy"), Pauser->GetName());
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("GAME_PAUSED"),
                              TEXT("The editor's pause is off, but the game paused itself (a pause menu or a title screen), so "
                                   "nothing ticks. Pass unpauseGame true to lift it, or let the game unpause: a widget's own "
                                   "timer runs only while the editor window is on screen."),
                              Paused);
    return true;
  }

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("state"), TEXT("resumed"));
  Resp->SetBoolField(TEXT("wasPaused"), bWasPaused);
  // Unpausing does not close the menu that paused the game: its focused button kept taking the jump key.
  const FString Focused = FocusedPieWidgetForMcp();
  if (!Focused.IsEmpty()) {
    McpHandlerUtils::AppendWarning(Resp, FString::Printf(
        TEXT("%s holds keyboard focus, so keys reach it before the game (a focused button takes Space and Enter as a "
             "press). If it belongs to a title or pause menu, the menu is still up: press its button with "
             "simulate_input type \"widget_click\" to go on as a player would."),
        *Focused));
  }

  SendAutomationResponse(Socket, RequestId, true,
                         bWasPaused ? TEXT("PIE session resumed") : TEXT("PIE was not paused; nothing changed"), Resp, FString());
  return true;
}
bool UEngineWireSubsystem::HandleControlEditorStepFrame(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  UWorld *Play = McpHandlerUtils::GetPlayWorld();
  if (!Play) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("NO_ACTIVE_SESSION"), TEXT("No active PIE session to step"), nullptr);
    return true;
  }

  // Every requested step happens in this one call, and the reply says how many
  // were taken (`steps`).
  int32 RequestedSteps = 1;
  if (Payload.IsValid()) {
    Payload->TryGetNumberField(TEXT("steps"), RequestedSteps);
  }
  // A frame can only be stepped by returning to the engine loop, so the count
  // is also the number of ticks this request stays open -- bounded so one call
  // cannot hold a socket indefinitely.
  constexpr int32 MaxStepFrames = 600;
  const int32 TotalSteps = FMath::Clamp(RequestedSteps, 1, MaxStepFrames);

  // A frame is only ordered here: the world runs it in its next tick, which lowers the flag. Returns until when to wait
  // for that (a minimized editor ticks three times a second).
  auto OrderFrame = [](UWorld *World) {
    McpPlaySession::StepByCall(*World);
    return FPlatformTime::Seconds() + 10.0;
  };

  // Takes the subsystem explicitly rather than capturing `this`, so the copy
  // held by the ticker below cannot outlive it.
  auto SendStepped = [](UEngineWireSubsystem *Self,
                        TSharedPtr<FMcpBridgeWebSocket> ReplySocket,
                        const FString &ReplyRequestId, int32 Stepped, int32 Asked, double Since) {
    // A step keeps the slow motion that was set, so "Stepped 6 frame(s)" at speed 0.1 advanced
    // 0.02 s, not the 0.2 s the caller assumed: say the speed, and the game time when steps are fixed.
    const UWorld *PlayWorld = McpHandlerUtils::GetPlayWorld();
    const AWorldSettings *Settings = PlayWorld ? PlayWorld->GetWorldSettings() : nullptr;
    const float Dilation = Settings ? Settings->GetEffectiveTimeDilation() : 1.0f;
    FString Message = Stepped == Asked ? FString::Printf(TEXT("Stepped %d frame(s)"), Stepped)
        : FString::Printf(TEXT("Stepped %d of %d frame(s): Play ended, or the game stopped ticking"), Stepped, Asked);
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    if (!FMath::IsNearlyEqual(Dilation, 1.0f)) {
      Message += FString::Printf(TEXT(" at game speed %.3g"), Dilation);
      Resp->SetNumberField(TEXT("timeDilation"), Dilation);
    }
    if (FApp::UseFixedTimeStep()) {
      Resp->SetNumberField(TEXT("gameSeconds"), Stepped * FApp::GetFixedDeltaTime() * Dilation);
    }
    // What the game logged during the steps (a light that cannot move because it is not Movable, an Accessed
    // None): a step read only the state afterwards, and why it had not changed stayed in the log.
    const TArray<FString> Logged = FMcpLogHistory::Get().WarningsSince(Since, 5);
    if (Logged.Num() > 0) {
      Resp->SetArrayField(TEXT("warnings"), McpHandlerUtils::ToJsonStringArray(Logged));
    }
    Resp->SetNumberField(TEXT("steps"), Stepped);
    Resp->SetStringField(TEXT("message"), Message);
    Self->SendAutomationResponse(ReplySocket, ReplyRequestId, true, Message,
                                 Resp, FString());
  };

  const double Since = FMcpLogHistory::Now();
  TWeakObjectPtr<UEngineWireSubsystem> WeakThis(this);
  FTSTicker::GetCoreTicker().AddTicker(
      FTickerDelegate::CreateLambda([WeakThis, Socket, RequestId, TotalSteps, OrderFrame, SendStepped, Since,
                                     Ran = 0, Deadline = OrderFrame(Play)](float) mutable {
        if (!WeakThis.IsValid()) {
          return false;
        }
        // This ticker can come round before the world has ticked (it does in the core tick that adds it). An order laid on
        // a frame not yet run was lost, and the reply left with the last order: 10 steps ran 9, or 8 inside a script,
        // whose next step came before the last frame, and the reply said 10.
        UWorld *World = McpHandlerUtils::GetPlayWorld();
        if (World && World->bDebugFrameStepExecution && FPlatformTime::Seconds() < Deadline) {
          return true;
        }
        if (World && !World->bDebugFrameStepExecution && ++Ran < TotalSteps) {
          Deadline = OrderFrame(World);
          return true;
        }
        // Every frame ran, or Play ended or stopped ticking: either way the reply gives the frames that ran.
        // From the core ticker, after the dispatch ended: inside the request's brackets again (principal, change watch,
        // undo block, journal), which a reply sent straight from here would skip.
        WeakThis->RunLatentReply(RequestId, TEXT("control_editor step_frame"),
          [Self = WeakThis.Get(), Socket, RequestId, Ran, TotalSteps, SendStepped, Since]() { SendStepped(Self, Socket, RequestId, Ran, TotalSteps, Since); });
        return false;
      }),
      0.0f);
  return true;
}
