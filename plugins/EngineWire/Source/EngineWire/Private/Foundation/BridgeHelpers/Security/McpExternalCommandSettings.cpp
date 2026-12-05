#include "Foundation/BridgeHelpers/Security/McpExternalCommandSettings.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace McpExternalCommandSettings
{
namespace
{
bool IsPlainWord(const FString& Value)
{
	if (Value.IsEmpty())
	{
		return false;
	}
	for (const TCHAR C : Value)
	{
		if (!FChar::IsAlnum(C) && C != TEXT('_') && C != TEXT('-') && C != TEXT('.'))
		{
			return false;
		}
	}
	return true;
}

bool PermitsExecutable(const FString& Value, FString& OutWhy)
{
	FString Path = Value.TrimStartAndEnd();
	if (Path.IsEmpty())
	{
		return true; // clears it: the encoder then refuses to run
	}
	if (Path.Contains(TEXT("\"")) || Path.Contains(TEXT("'")))
	{
		OutWhy = TEXT("ExecutablePath takes a path without quotes.");
		return false;
	}
	FPaths::NormalizeFilename(Path);
	if (!FPaths::GetBaseFilename(Path).Equals(TEXT("ffmpeg"), ESearchCase::IgnoreCase))
	{
		OutWhy = TEXT("ExecutablePath must name an ffmpeg executable (ffmpeg, ffmpeg.exe or a path to one).");
		return false;
	}
	if (!Path.Contains(TEXT("/")))
	{
		return true; // a bare name the engine finds on PATH
	}
	if (FPaths::IsRelative(Path))
	{
		OutWhy = TEXT("ExecutablePath must be a bare ffmpeg or an absolute path.");
		return false;
	}
	FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	FPaths::NormalizeDirectoryName(Project);
	FString Full = FPaths::ConvertRelativePathToFull(Path);
	if (FPaths::IsUnderDirectory(Full, Project))
	{
		OutWhy = TEXT("ExecutablePath may not point inside the project: files there can be written through the tools.");
		return false;
	}
	if (!IFileManager::Get().FileExists(*Full))
	{
		OutWhy = FString::Printf(TEXT("No file at %s."), *Full);
		return false;
	}
	return true;
}
} // namespace

bool PermitsWrite(const FString& Section, const FString& Key, const FString& Value, FString& OutWhy)
{
	FString Normalized = Section.TrimStartAndEnd();
	if (Normalized.StartsWith(TEXT("[")) && Normalized.EndsWith(TEXT("]")))
	{
		Normalized = Normalized.Mid(1, Normalized.Len() - 2);
	}
	const FString Encoder = CommandLineEncoderSettingsPath();
	const bool bEncoder = Normalized.Equals(Encoder, ESearchCase::IgnoreCase) ||
		Normalized.Equals(TEXT("MoviePipelineCommandLineEncoderSettings"), ESearchCase::IgnoreCase);
	if (!bEncoder)
	{
		return true;
	}
	if (Key.Equals(TEXT("ExecutablePath"), ESearchCase::IgnoreCase))
	{
		return PermitsExecutable(Value, OutWhy);
	}
	if (Key.Equals(TEXT("VideoCodec"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("AudioCodec"), ESearchCase::IgnoreCase) ||
		Key.Equals(TEXT("OutputFileExtension"), ESearchCase::IgnoreCase))
	{
		if (IsPlainWord(Value))
		{
			return true;
		}
		OutWhy = FString::Printf(TEXT("%s takes one word (letters, digits, _ - .), such as libx264, aac or mp4."), *Key);
		return false;
	}
	OutWhy = FString::Printf(TEXT("%s is part of the command line Movie Render Queue's encoder runs; set it in Project Settings > "
		"Movie Pipeline CLI Encoder."), *Key);
	return false;
}
} // namespace McpExternalCommandSettings
