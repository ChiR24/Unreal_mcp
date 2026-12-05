#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"

#include "Dom/JsonValue.h"
#include "Modules/ModuleManager.h"
#include "MoviePipelineCommandLineEncoder.h"
#include "MoviePipelineCommandLineEncoderSettings.h"
#include "MoviePipelineImageSequenceOutput.h"
#include "MoviePipelineOutputSetting.h"
#include "MoviePipelineVideoOutputBase.h"
#include MCP_MOVIE_PIPELINE_CONFIG_HEADER
#include "UObject/SoftObjectPath.h"

namespace McpSequenceMovieRender {
namespace {
// The engine's own MP4 writer: it encodes through Media Foundation, and its other platforms are a stub that fails
// every frame, so it is used only on Windows. Looked up by path so the module stays an optional plugin.
UClass *NativeMp4OutputClass() {
#if PLATFORM_WINDOWS
  return FSoftClassPath(TEXT("/Script/MovieRenderPipelineMP4Encoder.MoviePipelineMP4EncoderOutput")).ResolveClass();
#else
  return nullptr;
#endif
}

bool IsFrameOrVideoOutput(const UMoviePipelineSetting *Setting) {
  return Setting && (Setting->IsA<UMoviePipelineImageSequenceOutputBase>() || Setting->IsA<UMoviePipelineVideoOutputBase>() ||
                     Setting->IsA<UMoviePipelineCommandLineEncoder>());
}

void RemoveFrameAndVideoOutputs(MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config) {
  for (UMoviePipelineSetting *Setting : Config->GetUserSettings())
    if (IsFrameOrVideoOutput(Setting))
      Config->RemoveSetting(Setting);
}

UClass *ImageOutputClass(const FString &Format) {
  if (Format == TEXT("png")) return UMoviePipelineImageSequenceOutput_PNG::StaticClass();
  if (Format == TEXT("jpg") || Format == TEXT("jpeg")) return UMoviePipelineImageSequenceOutput_JPG::StaticClass();
  if (Format == TEXT("bmp")) return UMoviePipelineImageSequenceOutput_BMP::StaticClass();
  // By path: its header pulls in OpenEXR's own headers, which are not on this module's include path.
  // Its module is loaded first: the class is only there once it is.
  if (Format == TEXT("exr")) {
    FModuleManager::Get().LoadModule(TEXT("MovieRenderPipelineRenderPasses"));
    return FSoftClassPath(TEXT("/Script/MovieRenderPipelineRenderPasses.MoviePipelineImageSequenceOutput_EXR")).ResolveClass();
  }
  return nullptr;
}

// The encoder refuses at render time, deep in the queue, when a project setting it needs is empty; said here instead.
FString MissingEncoderSettings() {
  const UMoviePipelineCommandLineEncoderSettings *Settings = GetDefault<UMoviePipelineCommandLineEncoderSettings>();
  TArray<FString> Missing;
  if (Settings->ExecutablePath.IsEmpty()) Missing.Add(TEXT("ExecutablePath"));
  if (Settings->VideoCodec.IsEmpty()) Missing.Add(TEXT("VideoCodec"));
  if (Settings->AudioCodec.IsEmpty()) Missing.Add(TEXT("AudioCodec"));
  if (Settings->OutputFileExtension.IsEmpty()) Missing.Add(TEXT("OutputFileExtension"));
  return FString::Join(Missing, TEXT(", "));
}
} // namespace

TArray<TSharedPtr<FJsonValue>> DescribeOutputFormats(const MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config) {
  TArray<TSharedPtr<FJsonValue>> Out;
  if (Config)
    for (const UMoviePipelineSetting *Setting : Config->GetUserSettings())
      if (IsFrameOrVideoOutput(Setting) && Setting->IsEnabled())
        Out.Add(MakeShared<FJsonValueString>(Setting->GetClass()->GetName()));
  return Out;
}

// The command-line encoder reads the frames the job wrote and names the video after the file name format with its
// frame number tokens removed; frames named without one overwrite each other and the render fails ("Error exporting
// frame"), so a job that encodes always numbers its frames.
void NumberEncoderFrames(MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config, UMoviePipelineOutputSetting *Output) {
  const bool bEncodes = Config->GetUserSettings().ContainsByPredicate(
      [](const UMoviePipelineSetting *Setting) { return Setting && Setting->IsA<UMoviePipelineCommandLineEncoder>(); });
  if (bEncodes && Output && !Output->FileNameFormat.Contains(TEXT("{frame_number")))
    Output->FileNameFormat += TEXT(".{frame_number}");
}

bool ApplyOutputFormat(MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config, UMoviePipelineOutputSetting *Output,
                       const TSharedPtr<FJsonObject> &Payload, FString &OutMessage, FString &OutCode) {
  FString Format;
  if (!Payload->TryGetStringField(TEXT("outputFormat"), Format) || Format.IsEmpty())
    return NumberEncoderFrames(Config, Output), true;
  Format = Format.ToLower();
  if (UClass *ImageClass = ImageOutputClass(Format)) {
    RemoveFrameAndVideoOutputs(Config);
    Config->FindOrAddSettingByClass(ImageClass, true);
    return true;
  }
  if (Format == TEXT("exr")) {
    OutMessage = TEXT("outputFormat exr needs the Movie Render Pipeline's MovieRenderPipelineRenderPasses module, which did not load.");
    OutCode = TEXT("MODULE_NOT_FOUND");
    return false;
  }
  if (Format != TEXT("video")) {
    OutMessage = FString::Printf(TEXT("outputFormat must be png, jpg, bmp, exr or video, not '%s'."), *Format);
    OutCode = TEXT("INVALID_OUTPUT_FORMAT");
    return false;
  }
  if (UClass *Mp4 = NativeMp4OutputClass()) {
    RemoveFrameAndVideoOutputs(Config);
    Config->FindOrAddSettingByClass(Mp4, true);
    return true;
  }
  // Elsewhere the engine's command-line encoder turns the rendered frames (and the .wav, when audioOutput is on) into
  // one video after the render, and deletes the frames.
  const FString Missing = MissingEncoderSettings();
  if (!Missing.IsEmpty()) {
    OutMessage = FString::Printf(
        TEXT("Video output here runs the engine's command-line encoder, which needs %s set in Project Settings > Movie "
             "Pipeline CLI Encoder (system_control set_project_setting, section %s): an ffmpeg, e.g. libx264, aac, mp4."),
        *Missing, TEXT("/Script/MovieRenderPipelineCore.MoviePipelineCommandLineEncoderSettings"));
    OutCode = TEXT("ENCODER_NOT_CONFIGURED");
    return false;
  }
  // JPG frames: ffmpeg keeps their 4:2:0 chroma, and the engine's default encode command names no pixel format, so PNG
  // frames made a 4:4:4 H.264 video ("High 4:4:4 Predictive") that Electra and most players refuse ("No playable streams").
  RemoveFrameAndVideoOutputs(Config);
  Config->FindOrAddSettingByClass(UMoviePipelineImageSequenceOutput_JPG::StaticClass(), true);
  if (UMoviePipelineCommandLineEncoder *Encoder = Cast<UMoviePipelineCommandLineEncoder>(
          Config->FindOrAddSettingByClass(UMoviePipelineCommandLineEncoder::StaticClass(), true))) {
    Encoder->bDeleteSourceFiles = true;
    Encoder->bSkipEncodeOnRenderCanceled = true;
  }
  NumberEncoderFrames(Config, Output);
  return true;
}
} // namespace McpSequenceMovieRender

#endif
