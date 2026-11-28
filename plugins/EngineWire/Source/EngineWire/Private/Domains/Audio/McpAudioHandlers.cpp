#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Domains/Audio/McpAudioPrivate.h"

DEFINE_LOG_CATEGORY(LogMcpAudioHandlers);

bool UEngineWireSubsystem::HandleAudioAction(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
  // Tool-name dispatch hands this handler Action == "manage_audio"; the real verb then
  // lives in the payload (every runtime audio action fell through).
  FString Lower = Action.ToLower();
  if (Lower == TEXT("manage_audio"))
  {
    Lower = McpConsolidatedActions::GetPayloadSubAction(Payload);
  }
  if (!Lower.StartsWith(TEXT("create_sound_")) &&
      !Lower.StartsWith(TEXT("play_sound_")) &&
      !Lower.StartsWith(TEXT("set_sound_")) &&
      !Lower.StartsWith(TEXT("push_sound_")) &&
      !Lower.StartsWith(TEXT("pop_sound_")) &&
      !Lower.StartsWith(TEXT("create_audio_")) &&
      !Lower.StartsWith(TEXT("create_ambient_")) &&
      !Lower.StartsWith(TEXT("create_reverb_")) &&
      !Lower.StartsWith(TEXT("fade_sound")) &&
      !Lower.StartsWith(TEXT("set_audio_")) &&
      !Lower.StartsWith(TEXT("clear_sound_")) &&
      !Lower.StartsWith(TEXT("set_base_sound_")) &&
      !Lower.StartsWith(TEXT("prime_")) &&
      !Lower.StartsWith(TEXT("spawn_sound_")) &&
      Lower != TEXT("stop_sound") &&
      Lower != TEXT("pause_sound") &&
      Lower != TEXT("resume_sound") &&
      Lower != TEXT("analyze_acoustics") &&
      Lower != TEXT("compile_acoustics") &&
      Lower != TEXT("audit_acoustics") &&
      Lower != TEXT("bake_impulse_response") &&
      Lower != TEXT("audit_impulse_response") &&
      Lower != TEXT("compile_impact_sound") &&
      Lower != TEXT("audit_impact_sound") &&
      Lower != TEXT("analyze_music") &&
      Lower != TEXT("compile_adaptive_music") &&
      Lower != TEXT("audit_adaptive_music") &&
      Lower != TEXT("play_adaptive_music") &&
      Lower != TEXT("set_music_state") &&
      Lower != TEXT("compile_soundscape") &&
      Lower != TEXT("audit_soundscape") &&
      Lower != TEXT("compile_sweeteners") &&
      Lower != TEXT("audit_sweeteners") &&
      Lower != TEXT("play_sweeteners"))
  {
    return false;
  }

  if (!Payload.IsValid())
  {
    SendAutomationError(
        RequestingSocket,
        RequestId,
        TEXT("Audio payload missing"),
        TEXT("INVALID_PAYLOAD"));
    return true;
  }

  const McpAudioHandlers::FAudioActionHandler Handlers[] = {
      &McpAudioHandlers::HandlePlaybackActions,
      &McpAudioHandlers::HandleMeasureActions,
      &McpAudioHandlers::HandlePauseActions,
      &McpAudioHandlers::HandleAmbientActions,
      &McpAudioHandlers::HandleMixActions,
      &McpAudioHandlers::HandleComponentActions,
      &McpAudioHandlers::HandleSpatialActions,
      &McpAudioHandlers::HandleFadeAndReverbActions,
      &McpAudioHandlers::HandleAcousticsActions,
      &McpAudioHandlers::HandleAcousticCompileActions,
      &McpAudioHandlers::HandleConvolutionActions,
      &McpAudioHandlers::HandleModalActions,
      &McpAudioHandlers::HandleMusicActions,
      &McpAudioHandlers::HandleSoundscapeActions,
      &McpAudioHandlers::HandleSweetenerActions,
  };
  for (McpAudioHandlers::FAudioActionHandler Handler : Handlers)
  {
    if (Handler(this, RequestId, Lower, Payload, RequestingSocket))
    {
      return true;
    }
  }

  SendAutomationError(
      RequestingSocket,
      RequestId,
      FString::Printf(TEXT("Unsupported audio action '%s'"), *Action),
      TEXT("UNKNOWN_ACTION"));
  return true;
}
