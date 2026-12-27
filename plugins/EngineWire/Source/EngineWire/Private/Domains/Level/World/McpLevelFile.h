#pragma once

#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"

class AActor;
class USceneComponent;
class UWorld;
struct FAssetData;

namespace McpLevelHandlers {
/**
 * A saved level read without opening it: from memory where it is loaded (a sublevel, its unsaved changes included), else
 * from its file, never made a world. What that loaded goes again with this object; the open level, the undo history and
 * every unsaved change stay as they are.
 */
struct FMcpLevelFile {
  explicit FMcpLevelFile(const FString& LevelPath, const TCHAR* Param = TEXT("levelPath"));

  // The level's actors as control_actor list shows those of the open level: without the world's settings, the builder brush
  // and what is never listed. An actor in a file of its own is loaded; false, with Code and Message, for too many of those.
  bool Listed(TArray<AActor*>& OutActors);

  // The files of the level's actors that have one of their own, as the registry knows them, those in memory left out.
  TArray<FAssetData> ActorFiles() const;

  UWorld* World = nullptr; // null where the path names no level the caller may read: Code and Message say why
  FString PackageName;
  bool bInMemory = false;
  FString Code;
  FString Message;

  // The actor an actor file holds, loaded; null where it will not load.
  AActor* ActorOfFile(FName File);

private:
  McpHandlerUtils::FMcpLoadedToRead Loaded;
};

// Where a component stands as its file holds it: no world was made, so none is registered or has a world transform yet.
FTransform McpSavedTransform(const USceneComponent* Component);

// Whether LevelPath names the level open in the editor (Game/Maps/L_City and /Game/Maps/L_City.L_City do too).
bool McpNamesOpenLevel(const FString& LevelPath);
} // namespace McpLevelHandlers
