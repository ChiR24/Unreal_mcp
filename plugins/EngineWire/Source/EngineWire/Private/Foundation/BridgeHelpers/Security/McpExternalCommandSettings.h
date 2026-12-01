#pragma once

#include "CoreMinimal.h"

// Settings the engine turns into a process it launches. Movie Render Queue's command-line encoder runs
// ExecutablePath with a command line built by string substitution from its other fields, so a settings write
// through the tools could otherwise make the editor run any program with any arguments on the next render.
namespace McpExternalCommandSettings
{
/** The settings class whose fields build the encoder's command line. */
inline const TCHAR* CommandLineEncoderSettingsPath() { return TEXT("/Script/MovieRenderPipelineCore.MoviePipelineCommandLineEncoderSettings"); }

/**
 * Whether a write of Value to Section.Key may go through. Section is a settings class path (or a raw ini section
 * naming one). On the encoder's settings: ExecutablePath must name an ffmpeg (bare, found on PATH, or an existing
 * file outside the project, so a caller cannot plant one); VideoCodec, AudioCodec and OutputFileExtension take one
 * plain word; the fields that hold the command line itself are refused and stay a person's choice in Project Settings.
 */
bool PermitsWrite(const FString& Section, const FString& Key, const FString& Value, FString& OutWhy);
}
