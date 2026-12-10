#include "Domains/Level/World/McpLevelFileRead.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPathsRefusal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonValue.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/PackageName.h"
#include "PackageTools.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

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

// A bone in its mesh's space as the mesh's reference pose holds it: a component no world has never ran a pose.
FTransform RefPoseBone(const FReferenceSkeleton& Skeleton, int32 Bone) {
  FTransform Out = FTransform::Identity;
  const TArray<FTransform>& Pose = Skeleton.GetRefBonePose();
  for (int32 Depth = 0; Pose.IsValidIndex(Bone) && Depth < 1024; ++Depth) {
    Out = Out * Pose[Bone];
    Bone = Skeleton.GetParentIndex(Bone);
  }
  return Out;
}

// Where a bone or socket of Parent sits in Parent's own space, read from the mesh: a child attached there holds its
// relative transform in that space (control_actor attach with socketName).
FTransform SocketInParent(const USceneComponent* Parent, FName Socket) {
  if (Socket.IsNone()) {
    return FTransform::Identity;
  }
  if (const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Parent)) {
    const UStaticMesh* Mesh = Static->GetStaticMesh();
    const UStaticMeshSocket* Found = Mesh ? Mesh->FindSocket(Socket) : nullptr;
    return Found ? FTransform(Found->RelativeRotation, Found->RelativeLocation, Found->RelativeScale) : FTransform::Identity;
  }
  if (const USkeletalMeshComponent* Skinned = Cast<USkeletalMeshComponent>(Parent)) {
    const USkeletalMesh* Mesh = MCP_SKELETAL_MESH_ASSET(Skinned);
    if (!Mesh) {
      return FTransform::Identity;
    }
    const FReferenceSkeleton& Skeleton = Mesh->GetRefSkeleton();
    if (const USkeletalMeshSocket* Found = Mesh->FindSocket(Socket)) {
      return Found->GetSocketLocalTransform() * RefPoseBone(Skeleton, Skeleton.FindBoneIndex(Found->BoneName));
    }
    return RefPoseBone(Skeleton, Skeleton.FindBoneIndex(Socket));
  }
  return Parent->GetSocketTransform(Socket, RTS_Component);
}

// Where an actor stands as its file holds it: no world was made, so no component was registered and none has a world
// transform yet. It is composed the way USceneComponent composes it once registered: the relative transform on top of
// the parent's world transform at the bone or socket it is attached at, then each of absolute location, rotation and
// scale, where set, taken from the relative transform alone, apart from the other two.
FTransform SavedWorldTransform(const USceneComponent* Component, int32 Depth = 0) {
  if (!Component) {
    return FTransform::Identity;
  }
  const FTransform Relative = Component->GetRelativeTransform();
  const USceneComponent* Parent = Component->GetAttachParent();
  if (!Parent || Depth >= 64) {
    return Relative;
  }
  const FTransform ParentSocket =
      SocketInParent(Parent, Component->GetAttachSocketName()) * SavedWorldTransform(Parent, Depth + 1);
  FTransform World = Relative * ParentSocket;
  if (Component->IsUsingAbsoluteLocation()) {
    World.CopyTranslation(Relative);
  }
  if (Component->IsUsingAbsoluteRotation()) {
    World.CopyRotation(Relative);
  }
  if (Component->IsUsingAbsoluteScale()) {
    World.CopyScale3D(Relative);
  }
  return World;
}

AActor* ActorInPackage(UPackage* Package) {
  AActor* Found = nullptr;
  ForEachObjectWithPackage(Package, [&Found](UObject* Object) {
    Found = Found ? Found : Cast<AActor>(Object);
    return Found == nullptr;
  }, MCP_GET_OBJECTS_NO_NESTED);
  return Found;
}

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
    const FTransform World = SavedWorldTransform(Root);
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
  const FString Safe = SanitizeProjectRelativePath(LevelPath);
  const FString PackageName = Safe.IsEmpty() ? FString() : FPackageName::ObjectPathToPackageName(Safe);
  if (PackageName.IsEmpty() || !FPackageName::IsValidLongPackageName(PackageName)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    OutMessage = McpPathRefusalMessage(TEXT("objectPath"), LevelPath);
    return false;
  }
  if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(PackageName)) {
    OutCode = TEXT("PATH_NOT_PERMITTED");
    OutMessage = FString::Printf(TEXT("%s is outside the paths this caller may read."), *PackageName);
    return false;
  }
  UPackage* Package = FindPackage(nullptr, *PackageName);
  const bool bInMemory = Package != nullptr;
  if (!Package && !FPackageName::DoesPackageExist(PackageName)) {
    OutCode = TEXT("LEVEL_NOT_FOUND");
    OutMessage = FString::Printf(TEXT("No level at %s."), *PackageName);
    return false;
  }
  Package = Package ? Package : LoadPackage(nullptr, *PackageName, LOAD_NoWarn | LOAD_Quiet);
  UWorld* World = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
  TArray<UPackage*> Loaded;
  if (Package && !bInMemory) {
    Loaded.Add(Package);
  }
  if (!World || !World->PersistentLevel) {
    FText Ignored;
    UPackageTools::UnloadPackages(Loaded, Ignored, true);
    OutCode = TEXT("NOT_A_LEVEL");
    OutMessage = FString::Printf(TEXT("%s is not a level."), *PackageName);
    return false;
  }

  // In memory, every actor the level holds is read there, its own file or not (with its unsaved changes); read from the
  // file, the actor files are not loaded with the level.
  ULevel* Level = World->PersistentLevel;
  TArray<FLevelActorEntry> Entries;
  TSet<FName> Listed;
  for (AActor* Actor : Level->Actors) {
    if (Actor && (bInMemory || !Actor->IsPackageExternal())) {
      const FName File = Actor->IsPackageExternal() ? Actor->GetPackage()->GetFName() : FName();
      Entries.Add({Actor->GetName(), Actor->GetClass()->GetPathName(), Actor, File});
      Listed.Add(File);
    }
  }
  // A level read from its file, or a World Partition level in memory that streamed in only some of its actors: the
  // rest are counted and classed from the registry, and an actor file is loaded only when its row is listed below.
  if (Level->IsUsingExternalActors() && (!bInMemory || World->GetWorldPartition())) {
    TArray<FAssetData> Files;
    IAssetRegistry::GetChecked().GetAssetsByPath(FName(*ULevel::GetExternalActorsPath(PackageName)), Files, true, true);
    for (const FAssetData& File : Files) {
      if (!Listed.Contains(File.PackageName)) {
        Entries.Add({File.AssetName.ToString(), MCP_ASSET_DATA_GET_CLASS_PATH(File), nullptr, File.PackageName});
      }
    }
  }
  Entries.Sort([](const FLevelActorEntry& A, const FLevelActorEntry& B) { return A.Name < B.Name; });

  const int32 First = FMath::Clamp(Offset, 0, Entries.Num());
  const int32 End = FMath::Min(Entries.Num(), First + FMath::Max(Limit, 0));
  TArray<TSharedPtr<FJsonValue>> Rows;
  for (int32 At = First; At < End; ++At) {
    const FLevelActorEntry& Entry = Entries[At];
    AActor* Actor = Entry.Actor;
    if (!Actor && !Entry.ExternalPackage.IsNone()) {
      UPackage* File = FindPackage(nullptr, *Entry.ExternalPackage.ToString());
      if (!File) {
        File = LoadPackage(nullptr, *Entry.ExternalPackage.ToString(), LOAD_NoWarn | LOAD_Quiet);
        Loaded.Add(File);
      }
      Actor = File ? ActorInPackage(File) : nullptr;
    }
    Rows.Add(MakeShared<FJsonValueObject>(ActorRow(Entry, Actor)));
  }

  // As the open level's details name it: levelPath the world, packageName its map.
  Out->SetStringField(TEXT("levelPath"), World->GetPathName());
  Out->SetStringField(TEXT("packageName"), PackageName);
  Out->SetBoolField(TEXT("open"), false);
  Out->SetStringField(TEXT("readFrom"), bInMemory ? TEXT("memory") : TEXT("file"));
  // The map, or an actor of the level saved in a file of its own, changed and not saved.
  bool bUnsaved = bInMemory && Package->IsDirty();
  for (const AActor* Actor : Level->Actors) {
    bUnsaved = bUnsaved || (bInMemory && Actor && Actor->GetPackage()->IsDirty());
  }
  Out->SetBoolField(TEXT("unsaved"), bUnsaved);
  AddWorldFacts(World, Out);
  Out->SetNumberField(TEXT("actorCount"), Entries.Num());
  Out->SetArrayField(TEXT("actorClasses"), ClassCounts(Entries));
  Out->SetArrayField(TEXT("actors"), Rows);
  Out->SetBoolField(TEXT("hasMore"), End < Entries.Num());
  if (End < Entries.Num()) {
    Out->SetNumberField(TEXT("nextOffset"), End);
  }

  // Loaded only to be read: unloaded again, so the editor holds what it held before the call.
  World = nullptr;
  Level = nullptr;
  Entries.Reset();
  Loaded.Remove(nullptr);
  FText UnloadError;
  if (Loaded.Num() > 0 && !UPackageTools::UnloadPackages(Loaded, UnloadError, true)) {
    Out->SetStringField(TEXT("unloadWarning"), UnloadError.ToString());
  }
  return true;
}
} // namespace McpLevelHandlers
