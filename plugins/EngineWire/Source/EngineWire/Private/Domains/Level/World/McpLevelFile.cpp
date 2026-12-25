#include "Domains/Level/World/McpLevelFile.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPathsRefusal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "ActorEditorUtils.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

namespace McpLevelHandlers {
namespace {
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

// Composed the way USceneComponent composes it once registered: the relative transform on top of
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
} // namespace

FTransform McpSavedTransform(const USceneComponent* Component) {
  return SavedWorldTransform(Component);
}

bool McpNamesOpenLevel(const FString& LevelPath) {
  // Rooted as the reader roots it, so Game/Maps/L_City names the open /Game/Maps/L_City too.
  const UWorld* Open = McpHandlerUtils::GetEditorWorld();
  const FString Rooted = LevelPath.IsEmpty() ? FString() : SanitizeProjectRelativePath(LevelPath);
  return Open && !Rooted.IsEmpty() &&
         Open->GetOutermost()->GetName().Equals(FPackageName::ObjectPathToPackageName(Rooted), ESearchCase::IgnoreCase);
}

AActor* McpActorOfFile(FName File) {
  UPackage* Package = FindPackage(nullptr, *File.ToString());
  Package = Package ? Package : LoadPackage(nullptr, *File.ToString(), LOAD_NoWarn | LOAD_Quiet);
  AActor* Found = nullptr;
  if (Package) {
    ForEachObjectWithPackage(Package, [&Found](UObject* Object) {
      Found = Found ? Found : Cast<AActor>(Object);
      return Found == nullptr;
    }, MCP_GET_OBJECTS_NO_NESTED);
  }
  return Found;
}

FMcpLevelFile::FMcpLevelFile(const FString& LevelPath, const TCHAR* Param) {
  const FString Safe = SanitizeProjectRelativePath(LevelPath);
  PackageName = Safe.IsEmpty() ? FString() : FPackageName::ObjectPathToPackageName(Safe);
  if (PackageName.IsEmpty() || !FPackageName::IsValidLongPackageName(PackageName)) {
    Code = TEXT("INVALID_ARGUMENT");
    Message = McpPathRefusalMessage(Param, LevelPath);
    return;
  }
  if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(PackageName)) {
    Code = TEXT("PATH_NOT_PERMITTED");
    Message = FString::Printf(TEXT("%s is outside the paths this caller may read."), *PackageName);
    return;
  }
  // A package in memory with no level in it may be what one that was unloaded left behind: its file is read.
  UPackage* Package = FindPackage(nullptr, *PackageName);
  World = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
  bInMemory = World != nullptr;
  if (!World && !FPackageName::DoesPackageExist(PackageName)) {
    Code = TEXT("LEVEL_NOT_FOUND");
    Message = FString::Printf(TEXT("No level at %s."), *PackageName);
    return;
  }
  Package = World ? Package : LoadPackage(nullptr, *PackageName, LOAD_NoWarn | LOAD_Quiet);
  World = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
  if (!World || !World->PersistentLevel) {
    World = nullptr;
    Code = TEXT("NOT_A_LEVEL");
    Message = FString::Printf(TEXT("%s is not a level."), *PackageName);
  }
}

TArray<FAssetData> FMcpLevelFile::ActorFiles() const {
  TArray<FAssetData> Files;
  const ULevel* Level = World->PersistentLevel;
  // A level read from its file, or a World Partition level in memory that streamed in only some of its actors.
  if (Level->IsUsingExternalActors() && (!bInMemory || World->GetWorldPartition())) {
    IAssetRegistry::GetChecked().GetAssetsByPath(FName(*ULevel::GetExternalActorsPath(PackageName)), Files, true, true);
    TSet<FName> Here;
    for (const AActor* Actor : Level->Actors) {
      if (bInMemory && Actor && Actor->IsPackageExternal()) {
        Here.Add(Actor->GetPackage()->GetFName());
      }
    }
    Files.RemoveAll([&Here](const FAssetData& File) { return Here.Contains(File.PackageName); });
  }
  return Files;
}

bool FMcpLevelFile::Listed(TArray<AActor*>& OutActors) {
  constexpr int32 MostFiles = 2000;
  const TArray<FAssetData> Files = ActorFiles();
  // mcp-cap: input (a level with more actor files is refused, and the way to page it is named)
  if (Files.Num() > MostFiles) {
    Code = TEXT("TOO_MANY_ACTORS");
    Message = FString::Printf(TEXT("%s keeps %d actors in files of their own, and at most %d are loaded to be filtered: inspect get_level_details pages them by name."),
                              *PackageName, Files.Num(), MostFiles);
    return false;
  }
  TSet<AActor*> All;
  for (AActor* Actor : World->PersistentLevel->Actors) {
    All.Add(Actor);
  }
  for (const FAssetData& File : Files) {
    All.Add(McpActorOfFile(File.PackageName));
  }
  for (AActor* Actor : All) {
    if (Actor && Actor->IsEditable() && Actor->IsListedInSceneOutliner() && !Actor->IsTemplate() && !Actor->HasAnyFlags(RF_Transient) &&
        !FActorEditorUtils::IsABuilderBrush(Actor) && !Actor->IsA<AWorldSettings>()) {
      OutActors.Add(Actor);
    }
  }
  return true;
}
} // namespace McpLevelHandlers
