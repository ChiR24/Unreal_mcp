#include "Domains/Level/World/McpLevelFileRead.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Level/World/McpLevelFile.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

#include "AssetRegistry/AssetData.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonValue.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "UObject/Package.h"

namespace McpLevelHandlers {
namespace {
// One actor of the level: held in the map's own package, or in an actor file of its own (World Partition, or a level
// that uses external actors), which the registry lists without loading it.
struct FLevelActorEntry {
  FString Name;
  FString ClassPath;
  AActor* Actor = nullptr;
  FName ExternalPackage;
};

TSharedPtr<FJsonObject> ActorRow(const FLevelActorEntry& Entry, const AActor* Actor) {
  TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
  Row->SetStringField(TEXT("name"), Entry.Name);
  Row->SetStringField(TEXT("class"), Entry.ClassPath);
  Row->SetBoolField(TEXT("external"), !Entry.ExternalPackage.IsNone());
  if (!Actor) {
    return Row; // its actor file would not load: listed by what the registry says of it
  }
  Row->SetStringField(TEXT("label"), Actor->GetActorLabel());
  if (const USceneComponent* Root = Actor->GetRootComponent()) {
    // As control_actor list gives an actor of the open level.
    const FTransform World = McpSavedTransform(Root);
    Row->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(World.GetLocation()));
    Row->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(World.Rotator()));
    Row->SetObjectField(TEXT("scale"), McpHandlerUtils::VectorToJson(World.GetScale3D()));
    const AActor* Parent = Root->GetAttachParent() ? Root->GetAttachParent()->GetOwner() : nullptr;
    if (Parent) {
      Row->SetStringField(TEXT("attachedTo"), Parent->GetActorLabel());
    }
  }
  return Row;
}

TArray<TSharedPtr<FJsonValue>> ClassCounts(const TArray<FLevelActorEntry>& Entries) {
  TMap<FString, int32> Counts;
  for (const FLevelActorEntry& Entry : Entries) {
    ++Counts.FindOrAdd(Entry.ClassPath);
  }
  Counts.KeySort(TLess<FString>());
  Counts.ValueStableSort([](int32 A, int32 B) { return A > B; });
  TArray<TSharedPtr<FJsonValue>> Rows;
  for (const TPair<FString, int32>& Each : Counts) {
    TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("class"), Each.Key);
    Row->SetNumberField(TEXT("count"), Each.Value);
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  return Rows;
}

void AddWorldFacts(const UWorld* World, const TSharedPtr<FJsonObject>& Out) {
  const ULevel* Level = World->PersistentLevel;
  Out->SetBoolField(TEXT("isWorldPartition"), World->GetWorldPartition() != nullptr);
  Out->SetBoolField(TEXT("usesExternalActors"), Level && Level->IsUsingExternalActors());
  // As the open level's details name them (McpAppendLevelDetails).
  TSharedPtr<FJsonObject> Settings = MakeShared<FJsonObject>();
  Settings->SetBoolField(TEXT("worldPartitionEnabled"), World->GetWorldPartition() != nullptr);
  if (const AWorldSettings* WorldSettings = Level ? Level->GetWorldSettings(false) : nullptr) {
    const UClass* GameMode = WorldSettings->DefaultGameMode.Get();
    Settings->SetStringField(TEXT("class"), WorldSettings->GetClass()->GetPathName());
    Settings->SetStringField(TEXT("gameModeOverride"), GameMode ? GameMode->GetPathName() : FString());
    Settings->SetNumberField(TEXT("killZ"), WorldSettings->KillZ);
  }
  Out->SetObjectField(TEXT("worldSettings"), Settings);
  TArray<TSharedPtr<FJsonValue>> Streaming;
  for (const ULevelStreaming* Each : World->GetStreamingLevels()) {
    if (Each) {
      TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
      Row->SetStringField(TEXT("packageName"), Each->GetWorldAssetPackageName());
      Row->SetStringField(TEXT("class"), Each->GetClass()->GetName());
      Streaming.Add(MakeShared<FJsonValueObject>(Row));
    }
  }
  Out->SetArrayField(TEXT("streamingLevels"), Streaming);
}
} // namespace

bool McpReadLevelNotOpen(const FString& LevelPath, int32 Offset, int32 Limit, const TSharedPtr<FJsonObject>& Out,
                         FString& OutCode, FString& OutMessage) {
  FMcpLevelFile File(LevelPath, TEXT("objectPath"));
  if (!File.World) {
    OutCode = File.Code;
    OutMessage = File.Message;
    return false;
  }
  const bool bInMemory = File.bInMemory;

  // In memory, every actor the level holds is read there, its own file or not (with its unsaved changes); read from the
  // file, the actor files are not loaded with the level.
  const ULevel* Level = File.World->PersistentLevel;
  TArray<FLevelActorEntry> Entries;
  for (AActor* Actor : Level->Actors) {
    if (Actor && (bInMemory || !Actor->IsPackageExternal())) {
      Entries.Add({Actor->GetName(), Actor->GetClass()->GetPathName(), Actor, Actor->IsPackageExternal() ? Actor->GetPackage()->GetFName() : FName()});
    }
  }
  // The rest are counted and classed from the registry, and an actor file is loaded only when its row is listed below.
  for (const FAssetData& Each : File.ActorFiles()) {
    Entries.Add({Each.AssetName.ToString(), MCP_ASSET_DATA_GET_CLASS_PATH(Each), nullptr, Each.PackageName});
  }
  Entries.Sort([](const FLevelActorEntry& A, const FLevelActorEntry& B) { return A.Name < B.Name; });

  const int32 First = FMath::Clamp(Offset, 0, Entries.Num());
  const int32 End = FMath::Min(Entries.Num(), First + FMath::Max(Limit, 0));
  TArray<TSharedPtr<FJsonValue>> Rows;
  for (int32 At = First; At < End; ++At) {
    const FLevelActorEntry& Entry = Entries[At];
    const AActor* Actor = Entry.Actor || Entry.ExternalPackage.IsNone() ? Entry.Actor : File.ActorOfFile(Entry.ExternalPackage);
    Rows.Add(MakeShared<FJsonValueObject>(ActorRow(Entry, Actor)));
  }

  // As the open level's details name it: levelPath the world, packageName its map.
  Out->SetStringField(TEXT("levelPath"), File.World->GetPathName());
  Out->SetStringField(TEXT("packageName"), File.PackageName);
  Out->SetBoolField(TEXT("open"), false);
  Out->SetStringField(TEXT("readFrom"), bInMemory ? TEXT("memory") : TEXT("file"));
  // The map, or an actor of the level saved in a file of its own, changed and not saved.
  bool bUnsaved = bInMemory && File.World->GetPackage()->IsDirty();
  for (const AActor* Actor : Level->Actors) {
    bUnsaved = bUnsaved || (bInMemory && Actor && Actor->GetPackage()->IsDirty());
  }
  Out->SetBoolField(TEXT("unsaved"), bUnsaved);
  AddWorldFacts(File.World, Out);
  Out->SetNumberField(TEXT("actorCount"), Entries.Num());
  Out->SetArrayField(TEXT("actorClasses"), ClassCounts(Entries));
  Out->SetArrayField(TEXT("actors"), Rows);
  Out->SetBoolField(TEXT("hasMore"), End < Entries.Num());
  if (End < Entries.Num()) {
    Out->SetNumberField(TEXT("nextOffset"), End);
  }
  return true;
}
} // namespace McpLevelHandlers
