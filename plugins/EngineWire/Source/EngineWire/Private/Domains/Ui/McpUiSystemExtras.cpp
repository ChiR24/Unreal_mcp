#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

#include "Domains/ConsoleCommand/McpConsoleNamedSetting.h"
#include "Domains/Ui/McpUiPrivate.h"
#include "Domains/Render/McpRenderPrivate.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Render/McpViewportStats.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "HAL/IConsoleManager.h"

namespace McpUiHandlers {

namespace {

FString ReadFirstString(const TSharedPtr<FJsonObject> &Payload,
                        std::initializer_list<const TCHAR *> Keys) {
  for (const TCHAR *Key : Keys) {
    FString Value;
    if (Payload->TryGetStringField(Key, Value) && !Value.TrimStartAndEnd().IsEmpty()) {
      return Value.TrimStartAndEnd();
    }
  }
  return FString();
}

// "1920x1080" or width/height fields -> "1920x1080"; empty when absent.
FString ReadResolution(const TSharedPtr<FJsonObject> &Payload) {
  FString Resolution = ReadFirstString(Payload, {TEXT("resolution")});
  if (!Resolution.IsEmpty()) {
    return Resolution;
  }
  double Width = 0.0;
  double Height = 0.0;
  if (Payload->TryGetNumberField(TEXT("width"), Width) &&
      Payload->TryGetNumberField(TEXT("height"), Height) && Width > 0 && Height > 0) {
    return FString::Printf(TEXT("%dx%d"), static_cast<int32>(Width), static_cast<int32>(Height));
  }
  return FString();
}

bool RunConsole(UEngineWireSubsystem &Bridge, const FString &RequestId,
                const FString &Command, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  // Every derived command goes through the validated console_command path so
  // the CommandValidator policy applies exactly as for a direct call.
  TSharedPtr<FJsonObject> CommandPayload = McpHandlerUtils::CreateResultObject();
  CommandPayload->SetStringField(TEXT("command"), Command);
  return FMcpUiHandlerAccess::ConsoleCommand(Bridge, RequestId, CommandPayload, Socket);
}

// A display setting by the console variable this action names itself (a quality group, r.SetRes, r.FullScreenMode),
// which a caller held to paths may change; set_cvar's variable is the caller's to name, so it is not one.
bool RunNamedSetting(UEngineWireSubsystem &Bridge, const FString &RequestId,
                     const FString &Command, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  const FMcpConsoleNamedSetting Named(Command);
  return RunConsole(Bridge, RequestId, Command, Socket);
}

} // namespace

// The system_control actions that had describable contracts but no native
// implementation: each is a
// thin adapter onto an existing handler or a validated console command.
bool HandleSystemExtrasAction(UEngineWireSubsystem &Bridge,
                              const FString &RequestId, const FString &LowerSub,
                              const TSharedPtr<FJsonObject> &Payload,
                              TSharedPtr<FMcpBridgeWebSocket> Socket) {
  if (LowerSub == TEXT("lumen_update_scene")) {
    return McpRenderHandlers::HandleLumenUpdateScene(&Bridge, RequestId, Socket);
  }
  if (LowerSub == TEXT("spawn_category")) {
    return FMcpUiHandlerAccess::Debug(Bridge, RequestId, TEXT("spawn_category"), Payload, Socket);
  }
  if (LowerSub == TEXT("play_sound")) {
    TSharedPtr<FJsonObject> AudioPayload = McpHandlerUtils::CreateResultObject();
    AudioPayload->Values = Payload->Values;
    FString SoundPath = ReadFirstString(Payload, {TEXT("soundPath"), TEXT("assetPath"), TEXT("path")});
    if (SoundPath.IsEmpty()) {
      SoundPath = TEXT("/Engine/EditorSounds/Notifications/CompileSuccess_Cue");
    }
    AudioPayload->SetStringField(TEXT("soundPath"), SoundPath);
    AudioPayload->SetStringField(TEXT("assetPath"), SoundPath);
    return FMcpUiHandlerAccess::Audio(Bridge, RequestId, TEXT("play_sound_2d"), AudioPayload, Socket);
  }
  if (LowerSub == TEXT("add_widget_child")) {
    TSharedPtr<FJsonObject> Child = McpHandlerUtils::CreateResultObject();
    Child->SetStringField(TEXT("subAction"), TEXT("add_widget_component"));
    Child->SetStringField(TEXT("widgetPath"), ReadFirstString(Payload, {TEXT("widgetPath")}));
    Child->SetStringField(TEXT("componentType"), ReadFirstString(Payload, {TEXT("childClass")}));
    // add_widget_component reads slotName and parentSlot; componentName and parentName were
    // ignored, so the child got a generated name and landed under the root.
    Child->SetStringField(TEXT("slotName"), ReadFirstString(Payload, {TEXT("name")}));
    Child->SetStringField(TEXT("parentSlot"), ReadFirstString(Payload, {TEXT("parentName")}));
    Child->SetStringField(TEXT("text"), ReadFirstString(Payload, {TEXT("text")}));
    return FMcpUiHandlerAccess::WidgetAuthoring(Bridge, RequestId, Child, Socket);
  }
  if (LowerSub == TEXT("set_cvar")) {
    const FString Name = ReadFirstString(Payload, {TEXT("name"), TEXT("cvar"), TEXT("key"), TEXT("command")});
    FString Value;
    if (const TSharedPtr<FJsonValue> ValueField = Payload->TryGetField(TEXT("value"))) {
      if (ValueField->Type == EJson::Boolean) {
        Value = ValueField->AsBool() ? TEXT("1") : TEXT("0");
      } else if (ValueField->Type == EJson::Number) {
        Value = FString::SanitizeFloat(ValueField->AsNumber());
      } else {
        Value = ValueField->AsString();
      }
    }
    if (Name.IsEmpty()) {
      Bridge.SendAutomationError(Socket, RequestId, TEXT("name (or cvar, key or command) is required"), TEXT("INVALID_ARGUMENT"));
      return true;
    }
    // A value is set on a console variable: one this engine does not have (each version adds and drops some) is refused
    // by name, so a caller can tell it apart from a console command that failed.
    if (!Value.IsEmpty() && !IConsoleManager::Get().FindConsoleVariable(*Name)) {
      Bridge.SendAutomationError(Socket, RequestId,
                                 FString::Printf(TEXT("This engine has no console variable %s, so it cannot be set."), *Name),
                                 TEXT("CVAR_NOT_FOUND"));
      return true;
    }
    return RunConsole(Bridge, RequestId, Value.IsEmpty() ? Name : Name + TEXT(" ") + Value, Socket);
  }
  if (LowerSub == TEXT("set_quality")) {
    // category picks its scalability group (default view distance); level 0-4 is low to cinematic.
    static const TPair<const TCHAR *, const TCHAR *> Groups[] = {
        {TEXT("shadow"), TEXT("sg.ShadowQuality")},         {TEXT("texture"), TEXT("sg.TextureQuality")},
        {TEXT("effect"), TEXT("sg.EffectsQuality")},        {TEXT("postprocess"), TEXT("sg.PostProcessQuality")},
        {TEXT("foliage"), TEXT("sg.FoliageQuality")},       {TEXT("shading"), TEXT("sg.ShadingQuality")},
        {TEXT("reflection"), TEXT("sg.ReflectionQuality")}, {TEXT("global"), TEXT("sg.GlobalIlluminationQuality")},
        {TEXT("gi"), TEXT("sg.GlobalIlluminationQuality")}, {TEXT("anti"), TEXT("sg.AntiAliasingQuality")},
        {TEXT("view"), TEXT("sg.ViewDistanceQuality")}};
    const FString Category = ReadFirstString(Payload, {TEXT("category")}).ToLower();
    const TCHAR *Cvar = Category.IsEmpty() ? TEXT("sg.ViewDistanceQuality") : nullptr;
    for (const TPair<const TCHAR *, const TCHAR *> &Group : Groups) {
      if (Category.StartsWith(Group.Key)) {
        Cvar = Group.Value;
        break;
      }
    }
    // A category with no group of its own set the view distance and answered success.
    if (!Cvar) {
      Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("category '%s' is not viewDistance, shadow, texture, effects, postProcess, "
          "foliage, shading, reflection, globalIllumination or antiAliasing. Nothing was changed."), *Category), TEXT("INVALID_ARGUMENT"));
      return true;
    }
    double Level = GetJsonNumberField(Payload, TEXT("level"), 1.0);
    return RunNamedSetting(Bridge, RequestId, FString::Printf(TEXT("%s %d"), Cvar, FMath::Clamp(FMath::RoundToInt32(Level), 0, 4)), Socket);
  }
  if (LowerSub == TEXT("set_resolution")) {
    const FString Resolution = ReadResolution(Payload);
    if (Resolution.IsEmpty()) {
      Bridge.SendAutomationError(Socket, RequestId, TEXT("resolution (WxH) or width and height are required"), TEXT("INVALID_ARGUMENT"));
      return true;
    }
    bool bWindowed = true;
    Payload->TryGetBoolField(TEXT("windowed"), bWindowed);
    return RunNamedSetting(Bridge, RequestId, FString::Printf(TEXT("r.SetRes %s%s"), *Resolution, bWindowed ? TEXT("w") : TEXT("f")), Socket);
  }
  if (LowerSub == TEXT("set_fullscreen")) {
    bool bEnabled = true;
    const bool bHasEnabled = Payload->TryGetBoolField(TEXT("enabled"), bEnabled);
    // windowed is the inverse of enabled; both given and disagreeing is refused rather than guessed.
    bool bWindowed = false;
    if (Payload->TryGetBoolField(TEXT("windowed"), bWindowed)) {
      if (bHasEnabled && bEnabled == bWindowed) {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("enabled and windowed disagree; pass one of them"), TEXT("INVALID_ARGUMENT"));
        return true;
      }
      bEnabled = !bWindowed;
    }
    const FString Resolution = ReadResolution(Payload);
    if (!Resolution.IsEmpty()) {
      return RunNamedSetting(Bridge, RequestId, FString::Printf(TEXT("r.SetRes %s%s"), *Resolution, bEnabled ? TEXT("f") : TEXT("w")), Socket);
    }
    return RunNamedSetting(Bridge, RequestId, FString::Printf(TEXT("r.FullScreenMode %d"), bEnabled ? 0 : 2), Socket);
  }
  if (LowerSub == TEXT("profile")) {
    static const TMap<FString, FString> StatByType = {
        {TEXT("cpu"), TEXT("stat unit")},          {TEXT("gpu"), TEXT("stat gpu")},
        {TEXT("memory"), TEXT("stat memory")},     {TEXT("renderthread"), TEXT("stat scenerendering")},
        {TEXT("gamethread"), TEXT("stat game")},   {TEXT("all"), TEXT("stat unitgraph")}};
    FString ProfileType = ReadFirstString(Payload, {TEXT("profileType"), TEXT("type"), TEXT("statName"), TEXT("stat")}).ToLower();
    ProfileType.ReplaceInline(TEXT(" "), TEXT(""));
    bool bEnabled = true;
    Payload->TryGetBoolField(TEXT("enabled"), bEnabled);
    if (!bEnabled) {
      return RunConsole(Bridge, RequestId, TEXT("stat none"), Socket);
    }
    const FString *Command = StatByType.Find(ProfileType.IsEmpty() ? TEXT("cpu") : ProfileType);
    if (!Command) {
      Bridge.SendAutomationError(Socket, RequestId,
          FString::Printf(TEXT("Unknown profileType '%s' (CPU, GPU, Memory, RenderThread, GameThread, All)"), *ProfileType),
          TEXT("INVALID_ARGUMENT"));
      return true;
    }
    // A stat command toggles: sent while the stat was up, it hid it under a reply that said enabled.
    if (McpIsStatShown(Command->Mid(5))) {
      TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
      Result->SetStringField(TEXT("command"), *Command);
      Result->SetBoolField(TEXT("changed"), false);
      Bridge.SendAutomationResponse(Socket, RequestId, true,
          FString::Printf(TEXT("'%s' is already on screen; nothing was sent"), **Command), Result);
      return true;
    }
    return RunConsole(Bridge, RequestId, *Command, Socket);
  }
  if (LowerSub == TEXT("show_widget")) {
    const FString WidgetId = ReadFirstString(Payload, {TEXT("widgetId"), TEXT("widget"), TEXT("name")});
    const FString Message = ReadFirstString(Payload, {TEXT("message"), TEXT("text")});
    if (!WidgetId.IsEmpty() && !WidgetId.Equals(TEXT("notification"), ESearchCase::IgnoreCase)) {
      Bridge.SendAutomationError(Socket, RequestId,
          FString::Printf(TEXT("show_widget only shows an editor notification (widgetId 'notification'); '%s' cannot be shown"), *WidgetId),
          TEXT("INVALID_ARGUMENT"));
      return true;
    }
    FNotificationInfo Info(FText::FromString(Message.IsEmpty() ? TEXT("MCP notification") : Message));
    double Duration = GetJsonNumberField(Payload, TEXT("duration"), 4.0);
    Info.ExpireDuration = static_cast<float>(FMath::Clamp(Duration, 0.5, 60.0));
    FSlateNotificationManager::Get().AddNotification(Info);
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("widgetId"), TEXT("notification"));
    Result->SetStringField(TEXT("message"), Message);
    Result->SetNumberField(TEXT("duration"), Info.ExpireDuration);
    Bridge.SendAutomationResponse(Socket, RequestId, true, TEXT("Notification shown"), Result);
    return true;
  }
  return false;
}

} // namespace McpUiHandlers
