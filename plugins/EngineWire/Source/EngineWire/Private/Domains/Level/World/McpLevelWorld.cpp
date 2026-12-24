#include "Domains/Level/World/McpLevelWorldAccess.h"

#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Security/McpRedirectChain.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "UObject/Package.h"

namespace McpLevelHandlers {
TArray<ULevel*> GetAllLevelsFromWorld(UWorld* World) {
  TArray<ULevel*> Levels;
  if (!World) {
    return Levels;
  }

  if (World->PersistentLevel) {
    Levels.Add(World->PersistentLevel);
  }

  for (const ULevelStreaming* StreamingLevel : World->GetStreamingLevels()) {
    if (StreamingLevel) {
      ULevel* LoadedLevel = StreamingLevel->GetLoadedLevel();
      if (LoadedLevel) {
        Levels.Add(LoadedLevel);
      }
    }
  }
  return Levels;
}

// Whether the active caller may reach the level of Streaming, whose entry names Package: by that name, by the level it has
// loaded, and by where a redirector at that name leads (the engine follows one and can leave the entry's name as it was).
static bool MayReachStreamed(const ULevelStreaming& Streaming, const FString& Package) {
  using namespace McpCapabilityPrincipal;
  return !ActiveRequestIsPathRestricted() ||
         (ActiveRequestPermitsPath(Package) && ActiveRequestPermitsObject(Streaming.GetLoadedLevel()) &&
          McpRedirectChain::Follow(Package, [](const FString& Hop) { return ActiveRequestPermitsPath(Hop); }) ==
              McpRedirectChain::EVerdict::Ends);
}

// A bare suffix used to match too, so "Sub01" could stream "BigSub01" when that one came first.
TArray<ULevelStreaming*> FindStreamingLevels(UWorld* World, const FString& Name) {
  TArray<ULevelStreaming*> Matches;
  for (ULevelStreaming* Streaming : World->GetStreamingLevels()) {
    const FString Package = Streaming ? UWorld::RemovePIEPrefix(Streaming->GetWorldAssetPackageName()) : FString();
    const bool bExact = !Package.IsEmpty() && Package.Equals(Name, ESearchCase::IgnoreCase);
    if (!bExact && (Package.IsEmpty() || !Package.EndsWith(TEXT("/") + Name, ESearchCase::IgnoreCase))) {
      continue;
    }
    // A bare name says nothing to the gate of whose level it is: another caller's is not found by it.
    if (!MayReachStreamed(*Streaming, Package)) {
      continue;
    }
    if (bExact) {
      return {Streaming};
    }
    Matches.Add(Streaming);
  }
  return Matches;
}

bool IsUserSublevel(const ULevelStreaming* Streaming) {
  return !Streaming->HasAnyFlags(RF_Transient) && !Streaming->GetClass()->HasAnyClassFlags(CLASS_Transient);
}

ULevelStreaming* FindOneStreamingLevel(UWorld* World, const FString& Wanted, const FString& OpenLevel,
                                       TSharedPtr<FJsonObject>& OutLevels, FString& OutRefusal, const TCHAR*& OutCode) {
  const TArray<ULevelStreaming*> Matches = FindStreamingLevels(World, Wanted);
  TArray<FString> Loaded;
  for (const ULevel* Level : GetAllLevelsFromWorld(World)) {
    if (McpCapabilityPrincipal::ActiveRequestPermitsObject(Level)) {
      Loaded.Add(Level->GetOutermost()->GetName());
    }
  }
  OutLevels = McpHandlerUtils::CreateResultObject();
  OutLevels->SetArrayField(TEXT("levels"), McpHandlerUtils::ToJsonStringArray(Loaded));
  if (Matches.Num() == 1) {
    return Matches[0];
  }
  OutRefusal = FString::Printf(TEXT("%s is %s of the open level %s (its loaded levels: %s)."), *Wanted,
                               Matches.Num() > 1 ? TEXT("more than one sublevel") : TEXT("not a sublevel"), *OpenLevel,
                               *FString::Join(Loaded, TEXT(", ")));
  OutCode = Matches.Num() > 1 ? TEXT("AMBIGUOUS_LEVEL") : TEXT("SUBLEVEL_NOT_FOUND");
  return nullptr;
}
} // namespace McpLevelHandlers
