#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpSemanticError;

// options.select / options.omit (McpExecuteSelect.cpp): the caller keeps or drops fields of the reply's data by dotted
// path, so it reads what it asked for and nothing else.
namespace McpExecuteSelect
{
/** Each is an array of 1-32 paths of 1-128 characters: dotted names, crossing lists (actors.label, or actors[].label);
 * false (OutError set, INVALID_OPTIONS) when one is not. */
bool Validate(const TSharedPtr<FJsonObject>& Options, FMcpSemanticError& OutError);

/** True when the options carry select or omit. */
bool Wants(const TSharedPtr<FJsonObject>& Options);

/** select and omit as text for the idempotency fingerprint; empty without them. */
FString FingerprintPart(const TSharedPtr<FJsonObject>& Options);

/**
 * A copy of Data keeping only the selected paths (several paths into one list merge per item), then without the
 * omitted ones; Data and everything it shares are left as they are. A path that matched nothing adds one warning,
 * unless OutputSchema declares it and another path did match: a field that is there only when it applies (truncated, a
 * test's errors) is then answered by its absence. A path into the rows of an empty list matches: the list comes back empty.
 * The undo block stays whatever the paths say, and a picture stays under select (omit drops it).
 */
TSharedPtr<FJsonObject> Apply(const TSharedPtr<FJsonObject>& Options, const TSharedPtr<FJsonObject>& Data, TArray<FString>& OutWarnings,
                              const TSharedPtr<FJsonObject>& OutputSchema = nullptr);

/** What Apply puts back on Out, a fresh root (McpExecuteSelectKeep.cpp): Data's undo block, and its picture
 *  (imageBase64 with its mimeType). */
void KeepUndo(const TSharedPtr<FJsonObject>& Data, const TSharedPtr<FJsonObject>& Out);
void KeepPicture(const TSharedPtr<FJsonObject>& Data, const TSharedPtr<FJsonObject>& Out);

/** For a select or omit path that matched nothing in Data: " <where> holds: a, b, c." naming the fields that are
 *  there where the path stops (the data itself, an object, or the rows of a list the path crosses), at most twelve;
 *  empty when nothing can be named (a plain value, an empty list). A caller that guessed actors.label reads that the
 *  rows hold name, class and box, without a second call. */
FString FieldsAt(const TSharedPtr<FJsonObject>& Data, const FString& Path);

/** Whether an output schema declares the field Path names, a list crossed as select crosses one. */
bool Declares(const TSharedPtr<FJsonObject>& Schema, const FString& Path);
} // namespace McpExecuteSelect
