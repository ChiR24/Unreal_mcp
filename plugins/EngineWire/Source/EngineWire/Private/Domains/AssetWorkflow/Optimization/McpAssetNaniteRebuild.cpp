// Copyright (c) 2025 EngineWire Contributors
//
// asset.nanite_rebuild_mesh: Nanite on or off for one mesh, or for a whole list over many frames.

#include "Domains/AssetWorkflow/Optimization/McpAssetNanite.h"
#include "EngineWireSubsystem.h"
#include "Core/Requests/McpVisitAssets.h"
#include "Domains/AssetWorkflow/Optimization/McpMeshEditStep.h"
#include "Engine/SkeletalMesh.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/Diagnostics/McpLowMemory.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

#include "Dom/JsonObject.h"

namespace {
// Turns Nanite on (or off) for one mesh, rebuilds and saves it, and writes what it reads back into Resp, and what is to be
// warned of into Told. Returns why it could not, with OutCode, or an empty string.
FString McpNaniteRebuildOne(const FString &Given, bool bEnable, double TrianglePercent, const TSharedPtr<FJsonObject> &Resp,
                            const TSharedPtr<FJsonObject> &Told, FString &OutCode) {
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
  UObject *Mesh = McpLoadAsset(MeshPath);
  if (!McpAssetNanite::SettingsOf(Mesh)) {
    const bool bOld = Cast<USkeletalMesh>(Mesh) != nullptr;
    OutCode = bOld ? TEXT("FEATURE_UNAVAILABLE") : TEXT("MESH_NOT_FOUND");
    return bOld ? FString::Printf(TEXT("%s is a skeletal mesh, which Nanite draws from UE 5.5 on."), *MeshPath)
                : FString::Printf(TEXT("No static or skeletal mesh at %s"), *MeshPath);
  }
  // Engine meshes are shared by the editor itself: the rebuild would reach all of it, and is never saved.
  if (McpSafeOperations::IsEngineContentPackage(Mesh->GetOutermost()->GetName())) {
    OutCode = TEXT("ENGINE_CONTENT");
    return FString::Printf(TEXT("%s is engine content, which is not changed: duplicate it into /Game and set Nanite on the copy."), *MeshPath);
  }
  const FString Unfit = bEnable ? McpAssetNanite::WhyNot(Mesh) : FString();
  if (!Unfit.IsEmpty()) {
    OutCode = TEXT("NANITE_UNSUPPORTED_MATERIAL");
    return Unfit;
  }

  const TArray<UMaterialInterface *> Unflagged = bEnable ? McpAssetNanite::UnflaggedMaterials(Mesh) : TArray<UMaterialInterface *>();

  const FMcpMeshHandOver Step(Mesh, TEXT("set Nanite"));
  McpAssetNanite::Build(Mesh, bEnable, bEnable ? TOptional<float>(static_cast<float>(TrianglePercent / 100.0)) : TOptional<float>());
  if (bEnable) McpAssetNanite::Warn(Mesh, Told);
  if (!McpSafeAssetSave(Mesh)) {
    OutCode = TEXT("SAVE_FAILED");
    return FString::Printf(TEXT("Nanite was turned %s for %s, but the mesh could not be saved."), bEnable ? TEXT("on") : TEXT("off"), *MeshPath);
  }

  const FMeshNaniteSettings &After = *McpAssetNanite::SettingsOf(Mesh);
  Resp->SetStringField(TEXT("meshPath"), MeshPath);
  Resp->SetStringField(TEXT("meshName"), Mesh->GetName());
  Resp->SetBoolField(TEXT("naniteEnabled"), After.bEnabled);
  Resp->SetNumberField(TEXT("trianglePercent"), FMath::RoundToDouble(After.KeepPercentTriangles * 1000.0) / 10.0);
  Resp->SetBoolField(TEXT("rebuilt"), true);
  Resp->SetBoolField(TEXT("saved"), true);
  const TArray<TSharedPtr<FJsonValue>> Flagged = McpAssetNanite::FlagMaterials(Unflagged);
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
      const FString Error = McpNaniteRebuildOne(Given[Index], bEnable, TrianglePercent, Row, List->Resp, Code);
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
  const FString Error = McpNaniteRebuildOne(MeshPath, bEnable, TrianglePercent, Resp, Resp, Code);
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
