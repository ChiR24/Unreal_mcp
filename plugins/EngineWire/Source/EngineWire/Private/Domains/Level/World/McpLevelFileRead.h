#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace McpLevelHandlers {
/**
 * A level other than the open one, read without opening it: the editor's world, its selection and every unsaved change
 * stay as they are. A level already in memory (a loaded sublevel) is read there, unsaved changes included (a World
 * Partition level's actors not streamed in are taken from their files); any other is loaded from its file on its own,
 * never made a world, read, and unloaded again with the actor files it loaded.
 *
 * Out gets levelPath (the world's object path), packageName, open (false), readFrom (memory or file), unsaved,
 * isWorldPartition, usesExternalActors, worldSettings (class, gameModeOverride, killZ), streamingLevels, actorCount and
 * actorClasses (each class and its count, every actor counted: actor files are counted from the asset registry without
 * loading them), and the actors from Offset, at most Limit (name, label, class, location, rotation, attachedTo,
 * external), with hasMore and nextOffset. False with OutCode (INVALID_ARGUMENT, PATH_NOT_PERMITTED, LEVEL_NOT_FOUND,
 * NOT_A_LEVEL) and OutMessage when the path names no level the caller may read.
 */
bool McpReadLevelNotOpen(const FString& LevelPath, int32 Offset, int32 Limit, const TSharedPtr<FJsonObject>& Out,
                         FString& OutCode, FString& OutMessage);
} // namespace McpLevelHandlers
