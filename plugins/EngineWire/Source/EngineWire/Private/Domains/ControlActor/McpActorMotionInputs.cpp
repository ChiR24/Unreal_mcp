#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/ControlActor/Motion/McpMotionRun.h"
#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Engine/World.h"
#include "Foundation/Reflection/McpPropertyReflection.h"
#include "GameFramework/Pawn.h"
#include "InputCoreTypes.h"
#include "RHI.h"

// sample_motion's inputs and startWhen (FMcpMotionInput / FMcpMotionTrigger in
// ControlActorSupport.h). The run's ticker calls these on game time, so a jump
// pressed 0.6 s after a platform appears lands 0.6 s after it appears, however
// long the caller took to send the call.
namespace {
constexpr int32 McpMaxMotionInputs = 32;

// The same path simulate_input takes, so a key that moves the pawn there
// moves it here, but into the game only: a key no play session took is not
// handed to the focused editor panel.
bool McpSendMotionKey(const FString &Key, bool bDown) {
  bool bOk = false, bRouted = false, bPIE = false, bSlate = false;
  FString Message;
  SimulateEditorInputForMcp(bDown ? TEXT("key_down") : TEXT("key_up"), Key,
                            MakeShared<FJsonObject>(), bOk, bRouted, bPIE, bSlate, Message, EMcpKeyTarget::Game);
  return bRouted;
}

// "True" and "true" are one bool, and 3 and "3.000000" one number.
bool McpMotionValueMatches(const FString &Value, const FString &Wanted) {
  if (Value.Equals(Wanted, ESearchCase::IgnoreCase)) {
    return true;
  }
  return Value.IsNumeric() && Wanted.IsNumeric() &&
         FMath::IsNearlyEqual(FCString::Atod(*Value), FCString::Atod(*Wanted), 1e-4);
}
} // namespace

bool McpParseMotionInputs(const TSharedPtr<FJsonObject> &Payload,
                          TArray<FMcpMotionInput> &Out, FString &Error) {
  const TArray<TSharedPtr<FJsonValue>> *Items = nullptr;
  if (!Payload->TryGetArrayField(TEXT("inputs"), Items) || !Items) {
    return true;
  }
  if (Items->Num() > McpMaxMotionInputs) {
    Error = FString::Printf(TEXT("inputs takes at most %d key presses; got %d."), McpMaxMotionInputs,
                            Items->Num());
    return false;
  }
  for (int32 Index = 0; Index < Items->Num(); ++Index) {
    const TSharedPtr<FJsonObject> *Item = nullptr;
    FMcpMotionInput Input;
    if (!(*Items)[Index].IsValid() || !(*Items)[Index]->TryGetObject(Item) || !Item ||
        !(*Item)->TryGetStringField(TEXT("key"), Input.Key) || Input.Key.IsEmpty()) {
      Error = FString::Printf(TEXT("inputs[%d] needs a key, e.g. {\"key\":\"SpaceBar\",\"atSeconds\":0.3,"
                                   "\"holdSeconds\":0.2}."), Index);
      return false;
    }
    if (!FKey(*Input.Key).IsValid()) {
      Error = FString::Printf(TEXT("inputs[%d].key '%s' is not a key name (SpaceBar, D, A, Left, Enter...)."),
                              Index, *Input.Key);
      return false;
    }
    (*Item)->TryGetNumberField(TEXT("atSeconds"), Input.At);
    (*Item)->TryGetNumberField(TEXT("holdSeconds"), Input.Hold);
    Input.At = FMath::Max(0.0, Input.At);
    Input.Hold = FMath::Clamp(Input.Hold, 0.0, 30.0);
    Out.Add(Input);
  }
  return true;
}

bool McpInitMotionTrigger(AActor *Gate, const TSharedPtr<FJsonObject> &When, UWorld *World,
                          FMcpMotionTrigger &Out, FString &Error) {
  FString GateName, PropertyName;
  When->TryGetStringField(TEXT("actorName"), GateName);
  When->TryGetStringField(TEXT("propertyName"), PropertyName);
  if (!Gate || Gate->GetWorld() != World) {
    Error = FString::Printf(TEXT("startWhen.actorName '%s' is not in the world being sampled."), *GateName);
    return false;
  }
  Out.Property = PropertyName;
  // Whatever a sample reads under that name (McpMotionValueText): a property, a component's, a gameplay attribute.
  FString Held;
  if (!McpMotionValueText(Gate, PropertyName, Held)) {
    Error = FString::Printf(TEXT("startWhen.propertyName '%s' is not a property of %s, nor of one of its components (as "
                                 "Component.Property), nor a gameplay attribute it holds."), *PropertyName, *Gate->GetClass()->GetName());
    return false;
  }
  // Read by the value's own JSON type: TryGetBoolField coerces a number (non-zero)
  // and any string (FString::ToBool, so "2" is true) to a bool, and a startWhen on
  // Phase == 2 waited for "True" and never fired.
  const TSharedPtr<FJsonValue> EqualsValue = When->TryGetField(TEXT("equals"));
  const EJson EqualsType = EqualsValue.IsValid() ? EqualsValue->Type : EJson::None;
  if (EqualsType == EJson::Boolean) {
    Out.Equals = EqualsValue->AsBool() ? TEXT("True") : TEXT("False");
  } else if (EqualsType == EJson::Number) {
    Out.Equals = FString::SanitizeFloat(EqualsValue->AsNumber());
  } else if (EqualsType == EJson::String) {
    Out.Equals = EqualsValue->AsString();
  } else {
    Error = TEXT("startWhen.equals is required: the value to wait for, as samples show it (\"True\", 3, \"Walking\").");
    return false;
  }
  When->TryGetBoolField(TEXT("waitForChange"), Out.bWaitForChange);
  double MaxWait = 10.0;
  When->TryGetNumberField(TEXT("maxWaitSeconds"), MaxWait);
  Out.Actor = Gate;
  Out.WaitStart = World->GetTimeSeconds();
  Out.Deadline = Out.WaitStart + FMath::Clamp(MaxWait, 0.0, 30.0);
  return true;
}

// True on the tick the start condition is met. With waitForChange the value has
// to BECOME equals: a platform already solid when the call arrives is waited out,
// so the run starts as it next appears instead of partway through.
bool McpMotionTriggerFired(FMcpMotionTrigger &Trigger) {
  AActor *Gate = Trigger.Actor.Get();
  FString Value;
  if (!IsValid(Gate) || !McpMotionValueText(Gate, Trigger.Property, Value)) {
    return false;
  }
  const bool bMatch = McpMotionValueMatches(Value, Trigger.Equals);
  const bool bFired = bMatch && (Trigger.bSeen ? !McpMotionValueMatches(Trigger.Last, Trigger.Equals)
                                               : !Trigger.bWaitForChange);
  Trigger.Last = Value;
  Trigger.bSeen = true;
  return bFired;
}

// Why a startWhen never fired. The usual case is a value that already held when
// the call arrived: by default the run waits for it to CHANGE into equals, and a
// bare "startWhenTimeout" left the caller to guess that.
FString McpStartWhenTimeoutWarning(const FMcpMotionTrigger &Trigger) {
  const FString Name = Trigger.Property.IsEmpty() ? FString(TEXT("the property")) : Trigger.Property;
  if (Trigger.bWaitForChange && Trigger.bSeen && McpMotionValueMatches(Trigger.Last, Trigger.Equals)) {
    return FString::Printf(TEXT("startWhen: %s already read %s and never changed; by default the run starts ")
                           TEXT("only when the value CHANGES into equals. Pass waitForChange: false to start ")
                           TEXT("while it already holds."), *Name, *Trigger.Last);
  }
  return FString::Printf(TEXT("startWhen: %s never read %s within maxWaitSeconds (last read %s)."), *Name,
                         *Trigger.Equals, Trigger.bSeen ? *Trigger.Last : TEXT("nothing"));
}

// Game time stood still for seconds while the editor kept drawing frames: before this, the run sat out its whole
// real-time cap (25 s) for a single sample and the caller read it as a frozen actor.
FString McpGamePausedWarning(const UWorld *World) {
  return FString::Printf(TEXT("game time stopped advancing (the world %s paused): a title or pause menu holding the game ")
                         TEXT("(control_editor.simulate_input type \"widget_list\" names its buttons, type \"widget_click\" with ")
                         TEXT("widget presses one), control_editor pause, or a set_game_speed step_frame session. Unpause, then ")
                         TEXT("run again."), World && World->IsPaused() ? TEXT("reads") : TEXT("does not read"));
}

// Presses a pawn would move at: a key held down, or the jump key. A tapped letter types a word or answers a prompt, and a
// pawn that stands still at it is right: 30 of 42 warnings of a key the game did not act on were about such. So it is at a
// function key, held to let time pass and press nothing.
bool McpAsksToMove(const TArray<FMcpMotionInput> &Inputs) {
  return Inputs.ContainsByPredicate([](const FMcpMotionInput &Input) {
    const bool bFunction = Input.Key.StartsWith(TEXT("F")) && Input.Key.Mid(1).IsNumeric();
    return (Input.Hold >= 0.2 && !bFunction) || Input.Key.Equals(TEXT("SpaceBar"), ESearchCase::IgnoreCase);
  });
}

// Keys pressed while the player's pawn stood perfectly still never reached it:
// a title or pause menu was up, or the game had locked its input. The samples
// alone read like a level that blocks the way, so the reply says it, and what the pawn does stand against: a bot at a wall
// that draws nothing was told of menus for minutes.
FString McpIgnoredInputsWarning(const AActor *Actor, const TArray<FMcpMotionInput> &Inputs, int32 SampleCount,
                                const FBox &Extent) {
  // Before the pawn check: a play world with no player is exactly where a key finds nothing to take it.
  const FMcpMotionInput *Lost = Inputs.FindByPredicate([](const FMcpMotionInput &Input) { return Input.DownAt >= 0.0 && !Input.bRouted; });
  if (Lost) {
    return FString::Printf(TEXT("%s never reached the game (inputsApplied marks each such key routedToPIE false): "
                                "the play world has no player controller and its viewport did not take the key. It "
                                "was not sent to the editor either."),
                           *Lost->Key);
  }
  const APawn *Pawn = Cast<APawn>(Actor);
  if (!McpAsksToMove(Inputs) || SampleCount < 2 || !Pawn || !Pawn->IsPlayerControlled() || Extent.GetSize().GetMax() > 1.0) {
    return FString();
  }
  const FString Against = McpStandsAgainst(*Pawn);
  const FString Wall = Against.IsEmpty() ? FString()
      : FString::Printf(TEXT(". It stands against %s: a key that pushes it there moves nothing. If that is not why"), *Against);
  // As each key went down: a pressed menu button can close its menu, taking the focus away before the run ends.
  const FMcpMotionInput *Taken = Inputs.FindByPredicate([](const FMcpMotionInput &Input) { return !Input.Focused.IsEmpty(); });
  if (Taken) {
    return FString::Printf(TEXT("keys were pressed but the player's pawn never moved%s: %s held keyboard focus when %s "
                                "went down, so the keys went to it first (a focused button takes Space and Enter as a "
                                "press). If it belongs to a title or pause menu, press its button with "
                                "control_editor.simulate_input type \"widget_click\", then run again."),
                           *Wall, *Taken->Focused, *Taken->Key);
  }
  return FString::Printf(TEXT("keys were pressed but the player's pawn never moved%s the game did not act on them: a menu or pause "
                              "screen on top (control_editor.simulate_input type \"widget_list\" names its buttons, type \"widget_click\" "
                              "with widget presses one), or input locked by the game. A screenshot shows which."),
                         Wall.IsEmpty() ? TEXT(", so") : *(Wall + TEXT(",")));
}

// A slow editor steps PIE a third of a second at a time: every key and sample lands that late, so a 0.2 s jump
// held for 0.67 s and the samples read as the game's own behaviour. The run itself put the window up and the
// background throttle off, so a slow run is the render cost (video memory ran out once), never the throttle the
// warning used to blame.
FString McpSlowFrameWarning(double GameSeconds, int32 Frames) {
  const double PerFrame = Frames > 1 ? GameSeconds / Frames : 0.0;
  if (PerFrame < 0.1) {
    return FString();
  }
  // The renderer's own over-budget figure, the one its viewport prints: a game holding most of the GPU made a run crawl
  // at 5 fps, and only a screenshot showed why.
  const double OverMB = double(GDemotedLocalMemorySize) / (1024.0 * 1024.0);
  const FString Cause = OverMB >= 1.0
      ? FString::Printf(TEXT("video memory is %.0f MB over budget, so another application holds the GPU (a game?) or "
                             "the scene does not fit; free the GPU before timing anything"), OverMB)
      : FString(TEXT("a heavy scene"));
  return FString::Printf(TEXT("the game advanced %.2f s per frame (about %.0f fps), so inputs and samples landed "
                              "up to that late and holds ran long. The run had the editor window up and its "
                              "background throttle off, so the editor renders that slowly: %s. set_game_speed "
                              "fixed_delta_time makes timing exact; the console command r.ScreenPercentage 50 lowers "
                              "the render cost."),
                         PerFrame, 1.0 / PerFrame, *Cause);
}

// Presses and releases what is due at Elapsed game seconds into the run; when
// the run has ended, releases every key still down so none stays stuck. A key
// is never released in the frame it went down, or the game would not see it.
void McpApplyMotionInputs(TArray<FMcpMotionInput> &Inputs, double Elapsed, bool bRunEnded) {
  for (FMcpMotionInput &Input : Inputs) {
    if (!bRunEnded && Input.DownAt < 0.0 && Elapsed >= Input.At) {
      Input.Focused = FocusedPieWidgetForMcp();
      Input.bRouted = McpSendMotionKey(Input.Key, true);
      Input.PressWorld = McpHandlerUtils::GetPlayWorld();
      Input.DownAt = Elapsed;
      Input.DownFrame = GFrameCounter;
    }
    const bool bDue = bRunEnded || (Elapsed >= Input.At + Input.Hold && GFrameCounter >= Input.DownFrame + 2);
    if (Input.DownAt >= 0.0 && Input.UpAt < 0.0 && bDue) {
      // Only into the play world that took the press: a key that reached no game, or whose world stopped or was
      // replaced (a level reload ends the run), is held by nothing, and a new world must not see a release alone.
      if (Input.bRouted && Input.PressWorld.IsValid() && GEditor && Input.PressWorld.Get() == McpHandlerUtils::GetPlayWorld()) {
        McpSendMotionKey(Input.Key, false);
      }
      Input.UpAt = Elapsed;
    }
  }
}

TArray<TSharedPtr<FJsonValue>> McpMotionInputsJson(const TArray<FMcpMotionInput> &Inputs) {
  TArray<TSharedPtr<FJsonValue>> Out;
  for (const FMcpMotionInput &Input : Inputs) {
    TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
    Entry->SetStringField(TEXT("key"), Input.Key);
    Entry->SetNumberField(TEXT("at"), McpRoundTo(Input.At, 1000.0));
    Entry->SetNumberField(TEXT("hold"), McpRoundTo(Input.Hold, 1000.0));
    if (Input.DownAt >= 0.0) {
      Entry->SetNumberField(TEXT("down"), McpRoundTo(Input.DownAt, 1000.0));
      if (!Input.bRouted) {
        Entry->SetBoolField(TEXT("routedToPIE"), false);
      }
    }
    if (Input.UpAt >= 0.0) {
      Entry->SetNumberField(TEXT("up"), McpRoundTo(Input.UpAt, 1000.0));
    }
    Out.Add(MakeShared<FJsonValueObject>(Entry));
  }
  return Out;
}
