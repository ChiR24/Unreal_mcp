// Copyright (c) 2025 EngineWire Contributors
// Where a SaveGame's golden saves live: Tests/SaveFixtures/ followed by its package path, so two SaveGames of one name
// in different folders each keep their own. Earlier compiles named the folder for the SaveGame alone, and there the
// second of two same-named SaveGames wrote over the first's saves; a save there is this SaveGame's only when its bytes
// load as this class.
#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"

#include "Engine/Blueprint.h"
#include "GameFramework/SaveGame.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

namespace McpSaveSystem {
namespace {
FString FixtureRoot() { return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tests/SaveFixtures")); }

FString OldDir(const UBlueprint &SaveGame) { return FixtureRoot() / SaveGame.GetName(); }

TArray<FString> Saves(const FString &Dir) {
  TArray<FString> Files;
  IFileManager::Get().FindFiles(Files, *(Dir / TEXT("v*.sav")), true, false);
  return Files;
}

// The golden saves in Dir whose bytes load as SaveGame's class.
TArray<FString> OwnSaves(const UBlueprint &SaveGame, const FString &Dir) {
  TArray<FString> Out;
  for (const FString &File : Saves(Dir)) {
    TArray<uint8> Bytes;
    const USaveGame *Save = FFileHelper::LoadFileToArray(Bytes, *(Dir / File), FILEREAD_Silent) ? UGameplayStatics::LoadGameFromMemory(Bytes) : nullptr;
    if (Save && SaveGame.GeneratedClass && Save->GetClass() == SaveGame.GeneratedClass) {
      Out.Add(File);
    }
  }
  return Out;
}
} // namespace

FString FixtureDir(const UBlueprint &SaveGame) {
  FString Package = SaveGame.GetOutermost()->GetName();
  Package.RemoveFromStart(TEXT("/"));
  return FixtureRoot() / Package;
}

FString ReadFixtureDir(const UBlueprint &SaveGame) {
  const FString Dir = FixtureDir(SaveGame);
  const TArray<FString> Old = Saves(OldDir(SaveGame));
  // The old folder is read only while the new one is empty and every save in it is this class's.
  return Saves(Dir).Num() == 0 && Old.Num() > 0 && OwnSaves(SaveGame, OldDir(SaveGame)).Num() == Old.Num() ? OldDir(SaveGame) : Dir;
}

TArray<FString> AdoptOldFixtures(const UBlueprint &SaveGame, FString &OutWhy) {
  const FString Dir = FixtureDir(SaveGame), From = OldDir(SaveGame);
  TArray<FString> Moved;
  if (Saves(Dir).Num() > 0) {
    return Moved;
  }
  for (const FString &File : OwnSaves(SaveGame, From)) {
    const FString Json = FPaths::ChangeExtension(File, TEXT("json"));
    if (!IFileManager::Get().Move(*(Dir / File), *(From / File)) ||
        (IFileManager::Get().FileExists(*(From / Json)) && !IFileManager::Get().Move(*(Dir / Json), *(From / Json)))) {
      OutWhy = FString::Printf(TEXT("could not move the golden save %s from %s to %s"), *File, *From, *Dir);
      return Moved;
    }
    Moved.Add(File);
  }
  if (Moved.Num() > 0) {
    IFileManager::Get().DeleteDirectory(*From, false, false); // only when nothing else is left in it
  }
  return Moved;
}
} // namespace McpSaveSystem
