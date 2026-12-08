// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Raw sections of the project's config (online services, EOS artifacts, LiveOps hotfix rows) that no settings object
// owns: a key is written in place in DefaultEngine.ini (its other lines and comments kept as they are) and in the
// loaded config, so what is read back is what the next start of the editor or the game reads.

#include "CoreMinimal.h"

namespace McpIniEdit
{
/** False for text with a control character (a line break above all), which would end its ini line and start another. */
bool IsLineSafe(const FString& Text);

/** The project's Default<Name>.ini (Engine, Game). */
FString DefaultFile(const TCHAR* Name);

/**
 * Sets Key in Section of File and of the loaded config Branch (GEngineIni, GGameIni): one value as Key=Value, several (or
 * bArray) as an array that replaces the inherited one (!Key=ClearArray, then +Key=Value each). No values removes the
 * key's lines from the file and the key from the loaded config. False, with nothing written, when the file cannot be
 * read or written, or when Section, Key or a value would break its line (IsLineSafe; a ] in Section, an = in Key).
 */
bool Write(const FString& File, const FString& Branch, const FString& Section, const FString& Key, const TArray<FString>& Values, bool bArray = false);

/**
 * A config file as it was before a call wrote it, byte for byte, to put back when a later step fails. Whether the file
 * was there is kept apart from whether it was read: Take refuses a file that is there and cannot be read (nothing may
 * be written then, as it could not be put back), and Restore deletes only a file Take found absent.
 */
struct FFileBefore
{
	/** Reads File the first time (later calls answer as the first did); false, with OutWhy, for a file it cannot read. */
	bool Take(const FString& File, FString& OutWhy);
	/** File as Take found it: its bytes written back, or the file deleted when there was none. False, with OutWhy. */
	bool Restore(FString& OutWhy) const;

private:
	enum class EState : uint8 { Untaken, Absent, Read, Unreadable };
	EState State = EState::Untaken;
	FString Path;
	TArray<uint8> Bytes;
};

/** The string fields of a config struct value: (Name="A",Id=B) as Name -> A, Id -> B. */
TMap<FString, FString> ParseStruct(const FString& Value);

/** A struct value from its fields, quoted, in the given order. */
FString FormatStruct(const TArray<TPair<FString, FString>>& Fields);
} // namespace McpIniEdit
