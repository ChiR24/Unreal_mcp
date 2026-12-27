// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Optimization/McpAssetNanite.h"
#include "Domains/AssetWorkflow/Materials/McpAssetMeshMatSlots.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Dom/JsonObject.h"

#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Materials/Material.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshTypes.h"
#include "UObject/UObjectIterator.h"

namespace {
// A material draws on a Nanite mesh only with the Nanite usage flag. The editor sets a missing one as it registers the
// mesh's placed copies, or when it next draws them, but never saves it, and a packaged game then draws that surface
// without it. Where a material instance has flags of its own it holds them; before that the material did.
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
UMaterialInterface *McpNaniteFlagOwner(UMaterialInterface *Material) { return Material; }
bool McpNaniteHasFlag(UMaterialInterface *Owner) { return Owner->GetUsageByFlag(MATUSAGE_Nanite); }
void McpNaniteSetFlag(UMaterialInterface *Owner) { Owner->SetMaterialUsage(MATUSAGE_Nanite); }
#else
UMaterialInterface *McpNaniteFlagOwner(UMaterialInterface *Material) { return Material ? Material->GetMaterial() : nullptr; }
bool McpNaniteHasFlag(UMaterialInterface *Owner) { return static_cast<UMaterial *>(Owner)->GetUsageByFlag(MATUSAGE_Nanite); }
void McpNaniteSetFlag(UMaterialInterface *Owner) {
  bool bNeedsRecompile = false;
  static_cast<UMaterial *>(Owner)->SetMaterialUsage(bNeedsRecompile, MATUSAGE_Nanite);
}
#endif

McpMeshMaterials::FMeshSlots McpNaniteSlots(UObject *Mesh) {
  McpMeshMaterials::FMeshSlots Slots;
  Slots.Static = Cast<UStaticMesh>(Mesh);
  Slots.Skeletal = Cast<USkeletalMesh>(Mesh);
  return Slots;
}

const UObject *McpNaniteDrawnBy(const UMeshComponent &Component) {
  if (const UStaticMeshComponent *Static = Cast<UStaticMeshComponent>(&Component)) return Static->GetStaticMesh();
  const USkinnedMeshComponent *Skinned = Cast<USkinnedMeshComponent>(&Component);
  return Skinned ? MCP_SKINNED_ASSET_OF(*Skinned) : nullptr;
}

// A skeletal mesh has data for Nanite from UE 5.5 on, and tells of it by this count alone: its HasValidNaniteData is private.
template <typename TMesh> auto McpNaniteCount(const TMesh &Mesh, int) -> decltype(Mesh.GetNumNaniteTriangles()) { return Mesh.GetNumNaniteTriangles(); }
template <typename TMesh> int32 McpNaniteCount(const TMesh &, long) { return 0; }

// Nanite moves a mesh by its bones: morph targets, cloth and mesh deformers are not run on it.
FString McpNaniteStandsStill(const UObject *Mesh) {
  const USkeletalMesh *Moving = Cast<USkeletalMesh>(Mesh);
  const int32 Morphs = Moving ? Moving->GetMorphTargets().Num() : 0;
  const int32 Cloths = Moving ? Moving->GetMeshClothingAssets().Num() : 0;
  return Morphs + Cloths == 0 ? FString()
      : FString::Printf(TEXT("Nanite moves %s by its bones alone: its morph targets (%d) and cloth (%d) stand still on it. Turn it off again ")
                        TEXT("(asset.nanite_rebuild_mesh, enabled false) if the game plays them."), *Mesh->GetName(), Morphs, Cloths);
}
} // namespace

FMeshNaniteSettings *McpAssetNanite::SettingsOf(UObject *Mesh) {
  if (UStaticMesh *Static = Cast<UStaticMesh>(Mesh)) return &MCP_STATIC_MESH_NANITE_SETTINGS(Static);
  const FStructProperty *Held = Cast<USkeletalMesh>(Mesh) ? FindFProperty<FStructProperty>(USkeletalMesh::StaticClass(), TEXT("NaniteSettings")) : nullptr;
  return Held ? Held->ContainerPtrToValuePtr<FMeshNaniteSettings>(Mesh) : nullptr;
}

bool McpAssetNanite::HasData(const UObject *Mesh) {
  if (const UStaticMesh *Static = Cast<UStaticMesh>(Mesh)) return Static->HasValidNaniteData();
  const USkeletalMesh *Skeletal = Cast<USkeletalMesh>(Mesh);
  return Skeletal && McpNaniteCount(*Skeletal, 0) > 0;
}

int32 McpAssetNanite::Triangles(const UObject *Mesh) {
  if (const UStaticMesh *Static = Cast<UStaticMesh>(Mesh)) return Static->HasValidNaniteData() ? Static->GetNumNaniteTriangles() : Static->GetNumTriangles(0);
  const FSkeletalMeshRenderData *Data = CastChecked<USkeletalMesh>(Mesh)->GetResourceForRendering();
  return Data && Data->LODRenderData.Num() > 0 ? Data->LODRenderData[0].GetTotalFaces() : 0;
}

bool McpAssetNanite::IsTargeted() {
  const ITargetPlatform *Running = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
  TArray<FName> Formats;
  if (Running) Running->GetAllTargetedShaderFormats(Formats);
  return Formats.ContainsByPredicate([](FName Format) { return Format.ToString().Contains(TEXT("SM6")); });
}

// Only the switch and the kept share change; the mesh's other Nanite settings stay as they are. New settings do nothing
// until the render data is rebuilt.
void McpAssetNanite::Build(UObject *Mesh, bool bOn, const TOptional<float> &Keep) {
  const McpMeshMaterials::FMeshSlots Slots = McpNaniteSlots(Mesh);
  {
    TOptional<FScopedSkeletalMeshPostEditChange> Rebuild; // of a skeletal mesh and its placed copies, as this ends
    if (Slots.Skeletal) Rebuild.Emplace(Slots.Skeletal);
    FMeshNaniteSettings &Settings = *SettingsOf(Mesh);
    Settings.bEnabled = bOn;
    if (Keep.IsSet()) Settings.KeepPercentTriangles = Keep.GetValue();
  }
  if (Slots.Static) Slots.Static->Build(true);
  Mesh->MarkPackageDirty();
}

void McpAssetNanite::Warn(const UObject *Mesh, const TSharedPtr<FJsonObject> &Told) {
  if (!HasData(Mesh)) {
    const IConsoleVariable *InProject = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.ProjectEnabled"));
    const TCHAR *Why = InProject && InProject->GetInt() == 0 ? TEXT("the project has Nanite off (r.Nanite.ProjectEnabled=0)")
        : !IsTargeted() ? TEXT("the project is built for no SM6 shader format, which Nanite needs. On Windows that is +D3D12TargetedShaderFormats=PCD3D_SM6 under ")
                          TEXT("[/Script/WindowsTargetPlatform.WindowsTargetSettings] in DefaultEngine.ini, and a restart")
                        : TEXT("the asset holds no source geometry to build it from: import it from its file again");
    McpHandlerUtils::AppendWarning(Told, FString::Printf(TEXT("%s has Nanite on, but its build gave no Nanite data, so it is drawn as before: %s."), *Mesh->GetName(), Why));
  }
  const IConsoleVariable *Skinned = Cast<USkeletalMesh>(Mesh) ? IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.AllowSkinnedMeshes")) : nullptr;
  if (Skinned && Skinned->GetInt() == 0) {
    McpHandlerUtils::AppendWarning(Told, FString::Printf(TEXT("%s has Nanite on, but this project draws no skeletal mesh by it: r.Nanite.AllowSkinnedMeshes=1 under ")
                                                         TEXT("[/Script/Engine.RendererSettings] in DefaultEngine.ini allows it, after a restart."), *Mesh->GetName()));
  }
  const FString Still = McpNaniteStandsStill(Mesh);
  if (!Still.IsEmpty()) McpHandlerUtils::AppendWarning(Told, Still);
}

// Read before the build, which can set the flag itself. A copy in another team's level streamed into the caller's (its
// component's world is the caller's) is not the caller's to read: what it overrides a slot with would be flagged, saved
// and counted for the caller.
TArray<UMaterialInterface *> McpAssetNanite::UnflaggedMaterials(UObject *Mesh) {
  TArray<UMaterialInterface *> Used;
  const McpMeshMaterials::FMeshSlots Slots = McpNaniteSlots(Mesh);
  for (int32 Index = 0; Index < Slots.Num(); ++Index) Used.AddUnique(Slots.Material(Index));
  const UWorld *World = McpHandlerUtils::GetEditorWorld();
  for (TObjectIterator<UMeshComponent> It; It && World; ++It) {
    if (!IsValid(*It) || It->GetWorld() != World || McpNaniteDrawnBy(**It) != Mesh || !McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) continue;
    for (int32 Index = 0; Index < It->GetNumMaterials(); ++Index) Used.AddUnique(It->GetMaterial(Index));
  }
  TArray<UMaterialInterface *> Unflagged;
  for (UMaterialInterface *Material : Used) {
    UMaterialInterface *Owner = McpNaniteFlagOwner(Material);
    if (Owner && !McpNaniteHasFlag(Owner)) Unflagged.AddUnique(Owner);
  }
  return Unflagged;
}

// Nanite draws only opaque and masked materials (translucency is an off-by-default 5.8 experiment): a glass slot would show
// the default material, so such a mesh is left as it is.
FString McpAssetNanite::Undrawn(UObject *Mesh) {
  const McpMeshMaterials::FMeshSlots Slots = McpNaniteSlots(Mesh);
  for (int32 Index = 0; Index < Slots.Num(); ++Index) {
    const UMaterialInterface *Material = Slots.Material(Index);
    const EBlendMode Blend = Material ? Material->GetBlendMode() : BLEND_Opaque;
    if (Blend == BLEND_Opaque || Blend == BLEND_Masked) continue;
    return FString::Printf(TEXT("%s has a translucent material in slot '%s' (%s): Nanite draws only opaque and masked ")
                           TEXT("materials, and shows the default material in that slot."),
                           *Mesh->GetName(), *Slots.Name(Index).ToString(), *Material->GetName());
  }
  return FString();
}

FString McpAssetNanite::WhyNot(UObject *Mesh) {
  const FString Slot = Undrawn(Mesh);
  return Slot.IsEmpty() ? Slot : Slot + TEXT(" It was left without Nanite; give the slot an opaque or masked material first (process_asset process=mesh_materials), or keep it so.");
}

void McpAssetNanite::Switch(UObject *Mesh, bool bOn) {
  if (FMeshNaniteSettings *Settings = SettingsOf(Mesh)) Settings->bEnabled = bOn && WhyNot(Mesh).IsEmpty();
}

// After the build: gives each of them the flag (unless the build already did) and saves it.
TArray<TSharedPtr<FJsonValue>> McpAssetNanite::FlagMaterials(const TArray<UMaterialInterface *> &Unflagged) {
  TArray<TSharedPtr<FJsonValue>> Flagged;
  for (UMaterialInterface *Owner : Unflagged) {
    // Found through the mesh, not named: a path-restricted caller flags only materials inside its prefixes.
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Owner)) continue;
    if (!McpNaniteHasFlag(Owner)) McpNaniteSetFlag(Owner);
    const FString Package = Owner->GetOutermost()->GetName();
    if (!McpSafeOperations::IsEngineContentPackage(Package) && McpSafeAssetSave(Owner)) Flagged.Add(MakeShared<FJsonValueString>(Package));
  }
  return Flagged;
}

void McpAssetNanite::ForImport(const TArray<UObject *> &Imported, int32 Wanted, const TSharedPtr<FJsonObject> &Result) {
  const IConsoleVariable *InProject = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.ProjectEnabled"));
  for (UObject *Object : Imported) {
    const FMeshNaniteSettings *Settings = SettingsOf(Object);
    if (!Settings) continue;
    const bool bOn = Settings->bEnabled;
    const FString Unfit = WhyNot(Object);
    if (Wanted == INDEX_NONE) {
      const int32 Count = Triangles(Object);
      const bool bFits = Unfit.IsEmpty() && McpNaniteStandsStill(Object).IsEmpty();
      if (!bOn && Count >= 100000 && bFits && (!InProject || InProject->GetInt() != 0)) { // import_audit's default for a dense mesh
        McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("%s has %d triangles and Nanite off (a mesh written over keeps its own setting): ")
                                                               TEXT("nanite true on the import turns it on, or asset.nanite_rebuild_mesh now."), *Object->GetName(), Count));
      }
      continue;
    }
    const bool bWant = Wanted != 0 && Unfit.IsEmpty();
    if (bWant != bOn) Build(Object, bWant, TOptional<float>());
    if (bWant) {
      FlagMaterials(UnflaggedMaterials(Object));
      Warn(Object, Result);
    } else if (Wanted != 0) {
      McpHandlerUtils::AppendWarning(Result, Unfit);
    }
  }
}
