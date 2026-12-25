// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Optimization/McpAssetNanite.h"
#include "EngineWireSubsystem.h"
#include "Core/Requests/McpVisitAssets.h"
#include "Domains/AssetWorkflow/Optimization/McpMeshEditStep.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/Diagnostics/McpLowMemory.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Dom/JsonObject.h"
#include "Misc/EngineVersionComparison.h"

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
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

} // namespace

// Read before the build, which can set the flag itself. A copy in another team's level streamed into the caller's (its
// component's world is the caller's) is not the caller's to read: what it overrides a slot with would be flagged, saved
// and counted for the caller.
TArray<UMaterialInterface *> McpAssetNanite::UnflaggedMaterials(const UStaticMesh *StaticMesh) {
  TArray<UMaterialInterface *> Used;
  for (const FStaticMaterial &Slot : StaticMesh->GetStaticMaterials()) Used.AddUnique(Slot.MaterialInterface);
  const UWorld *World = McpHandlerUtils::GetEditorWorld();
  for (TObjectIterator<UStaticMeshComponent> It; It && World; ++It) {
    if (It->GetStaticMesh() != StaticMesh || It->GetWorld() != World || !McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) continue;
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
FString McpAssetNanite::Undrawn(const UStaticMesh &Mesh) {
  for (const FStaticMaterial &Slot : Mesh.GetStaticMaterials()) {
    const EBlendMode Blend = Slot.MaterialInterface ? Slot.MaterialInterface->GetBlendMode() : BLEND_Opaque;
    if (Blend == BLEND_Opaque || Blend == BLEND_Masked) continue;
    return FString::Printf(TEXT("%s has a translucent material in slot '%s' (%s): Nanite draws only opaque and masked ")
                           TEXT("materials, and shows the default material in that slot."),
                           *Mesh.GetName(), *Slot.MaterialSlotName.ToString(), *Slot.MaterialInterface->GetName());
  }
  return FString();
}

FString McpAssetNanite::WhyNot(const UStaticMesh &Mesh) {
  const FString Slot = Undrawn(Mesh);
  return Slot.IsEmpty() ? Slot : Slot + TEXT(" It was left without Nanite; give the slot an opaque or masked material first (process_asset process=mesh_materials), or keep it so.");
}

namespace {

// After the build: gives each of them the flag (unless the build already did) and saves it.
TArray<TSharedPtr<FJsonValue>> McpNaniteFlagMaterials(const TArray<UMaterialInterface *> &Unflagged) {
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

// Turns Nanite on (or off) for one mesh, rebuilds and saves it, and writes what it reads back into Resp. Returns why it
// could not, with OutCode, or an empty string.
FString McpNaniteRebuildOne(const FString &Given, bool bEnable, double TrianglePercent, const TSharedPtr<FJsonObject> &Resp,
                            FString &OutCode) {
  McpHandlerUtils::TrimMeshSources(); // what the meshes before it in a list left loaded: 48 of them, 13 GB
  const FString Low = McpLowMemory::Refusal(TEXT("The rebuild of ") + Given);
  if (!Low.IsEmpty()) {
    OutCode = TEXT("MEMORY_PRESSURE");
    return Low;
  }
  const FString MeshPath = SanitizeProjectRelativePath(Given);
  if (MeshPath.IsEmpty()) {
    OutCode = TEXT("SECURITY_VIOLATION");
    return McpPathRefusalMessage(TEXT("assetPath"), Given);
  }
  UStaticMesh *StaticMesh = LoadObject<UStaticMesh>(nullptr, *MeshPath);
  if (!StaticMesh) {
    OutCode = TEXT("MESH_NOT_FOUND");
    return FString::Printf(TEXT("Static mesh not found: %s"), *MeshPath);
  }
  // Engine meshes are shared by the editor itself: the rebuild would reach all of it, and is never saved.
  if (McpSafeOperations::IsEngineContentPackage(StaticMesh->GetOutermost()->GetName())) {
    OutCode = TEXT("ENGINE_CONTENT");
    return FString::Printf(TEXT("%s is engine content, which is not changed: duplicate it into /Game and set Nanite on the copy."), *MeshPath);
  }
  const FString Unfit = bEnable ? McpAssetNanite::WhyNot(*StaticMesh) : FString();
  if (!Unfit.IsEmpty()) {
    OutCode = TEXT("NANITE_UNSUPPORTED_MATERIAL");
    return Unfit;
  }

  const TArray<UMaterialInterface *> Unflagged = bEnable ? McpAssetNanite::UnflaggedMaterials(StaticMesh) : TArray<UMaterialInterface *>();

  const FMcpMeshHandOver Step(StaticMesh, TEXT("set Nanite"));
  // Only bEnabled and the kept share change; the mesh's other Nanite settings stay as they are.
  FMeshNaniteSettings &Settings = MCP_STATIC_MESH_NANITE_SETTINGS(StaticMesh);
  Settings.bEnabled = bEnable;
  if (bEnable) Settings.KeepPercentTriangles = static_cast<float>(TrianglePercent / 100.0);
  // New settings do nothing until the render data is rebuilt, and are gone on the next load
  // unless saved: this used to rebuild on 5.7+ only, save never, and echo the request back.
  StaticMesh->Build(true);
  StaticMesh->MarkPackageDirty();
  if (!McpSafeAssetSave(StaticMesh)) {
    OutCode = TEXT("SAVE_FAILED");
    return FString::Printf(TEXT("Nanite was turned %s for %s, but the mesh could not be saved."), bEnable ? TEXT("on") : TEXT("off"), *MeshPath);
  }

  const FMeshNaniteSettings &After = MCP_STATIC_MESH_NANITE_SETTINGS(StaticMesh);
  Resp->SetStringField(TEXT("meshPath"), MeshPath);
  Resp->SetStringField(TEXT("meshName"), StaticMesh->GetName());
  Resp->SetBoolField(TEXT("naniteEnabled"), After.bEnabled);
  Resp->SetNumberField(TEXT("trianglePercent"), FMath::RoundToDouble(After.KeepPercentTriangles * 1000.0) / 10.0);
  Resp->SetBoolField(TEXT("rebuilt"), true);
  Resp->SetBoolField(TEXT("saved"), true);
  const TArray<TSharedPtr<FJsonValue>> Flagged = McpNaniteFlagMaterials(Unflagged);
  if (Flagged.Num() > 0) Resp->SetArrayField(TEXT("materialsFlagged"), Flagged);
  return FString();
}

// What a call with assetPaths has done so far.
struct FMcpNaniteList {
  TArray<TSharedPtr<FJsonValue>> Rows;
  TArray<FString> Problems;
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  bool bOutOfMemory = false; // the rest would each be refused alike
};
} // namespace

void McpAssetNanite::ForImport(const TArray<UObject *> &Imported, int32 Wanted, const TSharedPtr<FJsonObject> &Result) {
  const IConsoleVariable *InProject = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.ProjectEnabled"));
  for (UObject *Object : Imported) {
    UStaticMesh *Mesh = Cast<UStaticMesh>(Object);
    if (!Mesh) continue;
    const bool bOn = MCP_STATIC_MESH_NANITE_ENABLED(Mesh);
    const FString Unfit = WhyNot(*Mesh);
    if (Wanted == INDEX_NONE) {
      const int32 Triangles = Mesh->GetNumTriangles(0);
      if (!bOn && Triangles >= 100000 && Unfit.IsEmpty() && (!InProject || InProject->GetInt() != 0)) { // import_audit's default for a dense mesh
        McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("%s has %d triangles and Nanite off (a mesh written over keeps its own setting): ")
                                                               TEXT("nanite true on the import turns it on, or asset.nanite_rebuild_mesh now."), *Mesh->GetName(), Triangles));
      }
      continue;
    }
    const bool bWant = Wanted != 0 && Unfit.IsEmpty();
    if (bWant != bOn) {
      MCP_STATIC_MESH_NANITE_SETTINGS(Mesh).bEnabled = bWant;
      Mesh->Build(true);
      Mesh->MarkPackageDirty();
    }
    if (bWant) McpNaniteFlagMaterials(UnflaggedMaterials(Mesh));
    else if (Wanted != 0) McpHandlerUtils::AppendWarning(Result, Unfit);
  }
}

bool UEngineWireSubsystem::HandleNaniteRebuildMesh(
    const FString &RequestId,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {

  // Percent of the source triangles Nanite keeps (the record's default: all of them).
  double TrianglePercent = GetJsonNumberField(Payload, TEXT("trianglePercent"), 100.0);
  TrianglePercent = FMath::Clamp(TrianglePercent, 0.0, 100.0);
  // enabled false turns Nanite off (the mesh draws its LODs again); the kept share is then left as it was.
  const bool bEnable = GetJsonBoolField(Payload, TEXT("enabled"), true);
  const TCHAR *State = bEnable ? TEXT("on") : TEXT("off");

  // The record declares assetPath (one mesh) and assetPaths (several).
  FString MeshPath;
  if (!Payload->TryGetStringField(TEXT("assetPath"), MeshPath) || MeshPath.IsEmpty()) {
    // A whole imported pack in one call: one row per mesh, and a mesh that fails does not stop the others. A mesh takes a
    // second or more, so they are done over many frames: 48 in one held the editor, and every other call, for four minutes.
    const TArray<TSharedPtr<FJsonValue>> *Paths = nullptr;
    if (!Payload->TryGetArrayField(TEXT("assetPaths"), Paths) || !Paths || Paths->Num() == 0) {
      SendAutomationError(Socket, RequestId,
                          TEXT("assetPath (or assetPaths) is required"),
                          TEXT("INVALID_ARGUMENT"));
      return true;
    }
    TArray<FString> Given;
    TArray<FSoftObjectPath> Meshes;
    for (const TSharedPtr<FJsonValue> &Value : *Paths) {
      Given.Add(Value.IsValid() ? Value->AsString() : FString());
      const FString Safe = SanitizeProjectRelativePath(Given.Last());
      Meshes.Emplace(Safe.IsEmpty() ? FString() : McpToObjectPath(Safe));
    }
    const TSharedRef<FMcpNaniteList> List = MakeShared<FMcpNaniteList>();
    const auto One = [List, Given, bEnable, TrianglePercent](int32 Index, UObject *) {
      if (List->bOutOfMemory) return;
      TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
      Row->SetStringField(TEXT("assetPath"), Given[Index]);
      FString Code;
      const FString Error = McpNaniteRebuildOne(Given[Index], bEnable, TrianglePercent, Row, Code);
      if (!Error.IsEmpty()) {
        Row->SetStringField(TEXT("error"), Error);
        List->Problems.Add(Error);
      }
      // A row without an error was rebuilt and saved; its name and path are the one given.
      for (const TCHAR *Field : {TEXT("meshName"), TEXT("rebuilt"), TEXT("saved")}) Row->RemoveField(Field);
      FString Read;
      if (Row->TryGetStringField(TEXT("meshPath"), Read) && Read == Given[Index]) Row->RemoveField(TEXT("meshPath"));
      List->Rows.Add(MakeShared<FJsonValueObject>(Row));
      List->Resp->SetArrayField(TEXT("meshes"), List->Rows);
      List->bOutOfMemory = Code == TEXT("MEMORY_PRESSURE");
    };
    const auto Answer = [List, RequestId, Socket, State, TrianglePercent, Count = Paths->Num()](UEngineWireSubsystem &Live) {
      const int32 Failed = List->Problems.Num();
      FString Said = FString::Printf(TEXT("Nanite %s for %d of %d meshes, keeping %.1f%% of their triangles; rebuilt and saved"),
                                     State, List->Rows.Num() - Failed, Count, TrianglePercent);
      if (Failed > 0) Said += TEXT("; ") + List->Problems[0] + (Failed > 1 ? FString::Printf(TEXT(" (%d more under meshes)"), Failed - 1) : FString());
      Live.SendAutomationResponse(Socket, RequestId, Failed == 0, Said, List->Resp, Failed > 0 ? FString(TEXT("NANITE_PARTIAL")) : FString());
    };
    McpVisitAssets(*this, RequestId, TEXT("manage_asset nanite_rebuild_mesh"), Socket, Meshes, One, Answer, 1.0, List->Resp);
    return true;
  }

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  FString Code;
  const FString Error = McpNaniteRebuildOne(MeshPath, bEnable, TrianglePercent, Resp, Code);
  if (!Error.IsEmpty()) {
    SendAutomationError(Socket, RequestId, Error, Code);
    return true;
  }
  FString MeshName;
  Resp->TryGetStringField(TEXT("meshName"), MeshName);
  const TArray<TSharedPtr<FJsonValue>> *Flagged = nullptr;
  const FString FlagNote = Resp->TryGetArrayField(TEXT("materialsFlagged"), Flagged) && Flagged
      ? FString::Printf(TEXT("; gave %d of its materials the Nanite usage flag and saved them"), Flagged->Num()) : FString();
  SendAutomationResponse(Socket, RequestId, true,
                         FString::Printf(TEXT("Nanite %s for %s, keeping %.1f%% of its triangles; rebuilt and saved%s"),
                                         State, *MeshName, Resp->GetNumberField(TEXT("trianglePercent")), *FlagNote),
                         Resp, FString());
  return true;
}
