#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Domains/Foliage/McpFoliagePrivate.h"
#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"

namespace McpFoliageHandlers {

AInstancedFoliageActor* GetOrCreateFoliageActorForWorldSafe(UWorld* World, bool bCreateIfNone)
{
  if (!World) {
    return nullptr;
  }

  if (World->GetWorldPartition()) {
    if (UActorPartitionSubsystem* ActorPartitionSubsystem =
            World->GetSubsystem<UActorPartitionSubsystem>()) {
      if (ActorPartitionSubsystem->IsLevelPartition()) {
        return AInstancedFoliageActor::GetInstancedFoliageActorForCurrentLevel(
            World, bCreateIfNone);
      }
    }
  }

  TActorIterator<AInstancedFoliageActor> It(World);
  if (It) {
    return *It;
  }

  if (!bCreateIfNone) {
    return nullptr;
  }

  FActorSpawnParameters SpawnParams;
  SpawnParams.ObjectFlags |= RF_Transactional;
  SpawnParams.OverrideLevel = World->PersistentLevel;
  return World->SpawnActor<AInstancedFoliageActor>(SpawnParams);
}

UFoliageType* ResolveFoliageTypeOrMesh(UEngineWireSubsystem& Bridge, const FString& RequestId,
                                       TSharedPtr<FMcpBridgeWebSocket> Socket, FString& InOutPath, bool bMayCreate)
{
  UFoliageType* Type = McpAssetExists(InOutPath)
                           ? LoadObject<UFoliageType>(nullptr, *InOutPath) : nullptr;
  UStaticMesh* Mesh = Type ? nullptr : LoadObject<UStaticMesh>(nullptr, *InOutPath, nullptr, LOAD_NoWarn);
  if (Mesh) {
    // The asset shares its package's name, so the next call finds and reuses it.
    const FString AutoPath = FString::Printf(TEXT("/Game/Foliage/Auto_%s"), *FPaths::GetBaseFilename(InOutPath));
    Type = McpAssetExists(AutoPath) ? LoadObject<UFoliageType>(nullptr, *AutoPath) : nullptr;
    if (!Type && !bMayCreate) {
      // Read as the auto type would be, written nowhere: its path is the one a write would give it.
      UFoliageType_InstancedStaticMesh* Transient = NewObject<UFoliageType_InstancedStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
      Transient->SetStaticMesh(Mesh);
      Transient->Density = 100.0f;
      InOutPath = AutoPath + TEXT(".") + FPackageName::GetShortName(AutoPath);
      return Transient;
    }
    if (!Type) {
      // Refused when an asset of another kind already holds the auto path: a bare CreatePackage handed back its
      // package, and the type made in it was a fatal error (the asset in memory) or saved over it (on disk only).
      FString CreateError, CreateCode;
      UPackage* AutoPackage = McpCreatePackageForNewAsset(AutoPath, CreateError, CreateCode);
      if (!AutoPackage) {
        Bridge.SendAutomationError(Socket, RequestId, CreateError, CreateCode);
        return nullptr;
      }
      UFoliageType_InstancedStaticMesh* AutoType = NewObject<UFoliageType_InstancedStaticMesh>(
          AutoPackage, FName(*FPackageName::GetShortName(AutoPath)), RF_Public | RF_Standalone | RF_Transactional);
      AutoType->SetStaticMesh(Mesh);
      AutoType->Density = 100.0f;
      AutoType->ReapplyDensity = true;
      McpSafeAssetSave(AutoType);
      Type = AutoType;
    }
  }
  if (!Type) {
    Bridge.SendAutomationError(Socket, RequestId,
        FString::Printf(TEXT("Foliage type asset not found: %s (also tried as StaticMesh)"), *InOutPath),
        TEXT("ASSET_NOT_FOUND"));
    return nullptr;
  }
  InOutPath = Type->GetPathName();
  return Type;
}

void EnsureInstancedUsage(TConstArrayView<const UFoliageType*> Types, FJsonObject& Out)
{
  // What each type draws: its override for a slot, or the mesh's own material.
  TArray<UMaterialInterface*> Materials;
  for (const UFoliageType* Type : Types) {
    const UFoliageType_InstancedStaticMesh* Instanced = Cast<UFoliageType_InstancedStaticMesh>(Type);
    const UStaticMesh* Mesh = Instanced ? Instanced->GetStaticMesh() : nullptr;
    for (int32 Slot = 0; Mesh && Slot < Mesh->GetStaticMaterials().Num(); ++Slot) {
      UMaterialInterface* Override = nullptr;
      if (Instanced->OverrideMaterials.IsValidIndex(Slot)) {
        Override = Instanced->OverrideMaterials[Slot];
      }
      UMaterialInterface* Own = Mesh->GetStaticMaterials()[Slot].MaterialInterface;
      Materials.Add(Override ? Override : Own);
    }
  }
  McpMaterialUsage::EnsureForMaterials(Materials, MATUSAGE_InstancedStaticMeshes, true, Out);
}

AInstancedFoliageActor* RequireFoliageActor(UEngineWireSubsystem& Bridge, const FString& RequestId,
                                            TSharedPtr<FMcpBridgeWebSocket> Socket)
{
  UWorld* World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    Bridge.SendAutomationError(Socket, RequestId, TEXT("Editor world not available"), TEXT("EDITOR_NOT_AVAILABLE"));
    return nullptr;
  }
  AInstancedFoliageActor* IFA = GetOrCreateFoliageActorForWorldSafe(World, true);
  if (!IFA) {
    Bridge.SendAutomationError(Socket, RequestId, TEXT("Failed to get foliage actor"), TEXT("FOLIAGE_ACTOR_FAILED"));
  }
  return IFA;
}

}
