#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class ULevel;
class ULevelStreaming;
class UWorld;

namespace McpLevelHandlers {
TArray<ULevel*> GetAllLevelsFromWorld(UWorld* World);

/** Whether the running request's caller may reach the level of Streaming: by the name its entry has, by the level it has
 *  loaded, and by where a redirector at that name leads (the engine follows one and can leave the entry's name as it
 *  was). */
bool MayReachStreamed(const ULevelStreaming& Streaming);

/** The streaming levels whose package (PIE prefix removed) is Name or ends in /Name; an exact path wins outright. One
 *  the running request's caller may not reach (MayReachStreamed) is passed over, as if the world did not stream it. */
TArray<ULevelStreaming*> FindStreamingLevels(UWorld* World, const FString& Name);

/** World's streaming entry for exactly the package Package, loaded or not; null when it has none (McpLevelAddSublevel.cpp). */
ULevelStreaming* ExistingSublevel(UWorld& World, const FString& Package);

/** False for a Level Instance's level or one loaded at run time: a transient entry the open level never saves, which
 *  the Levels panel leaves out. */
bool IsUserSublevel(const ULevelStreaming* Streaming);

/** The one streaming level Wanted names (FindStreamingLevels). OutLevels is {levels: the world's loaded levels, those the
 *  caller may see} for this refusal and the caller's own; with no match or several, null, and OutRefusal and OutCode say
 *  which, naming OpenLevel and those levels. */
ULevelStreaming* FindOneStreamingLevel(UWorld* World, const FString& Wanted, const FString& OpenLevel,
                                       TSharedPtr<FJsonObject>& OutLevels, FString& OutRefusal, const TCHAR*& OutCode);
} // namespace McpLevelHandlers
