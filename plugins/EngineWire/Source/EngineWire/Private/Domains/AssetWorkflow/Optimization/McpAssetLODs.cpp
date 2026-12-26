// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/Diagnostics/McpLowMemory.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsLods.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "Domains/AssetWorkflow/Optimization/McpMeshEditStep.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

#include "Dom/JsonObject.h"

#include "Engine/SkeletalMesh.h"
#if __has_include("Engine/SkinnedAssetCommon.h") // FSkeletalMeshLODInfo on 5.1+; SkeletalMesh.h includes it only from 5.5
#include "Engine/SkinnedAssetCommon.h"
#endif
#include "Engine/StaticMesh.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "LODUtilities.h"
#include "Rendering/SkeletalMeshModel.h"

// An LOD imported from its own file, or modelled, is the artist's work, not a reduction: it is replaced only when asked.
static FString OwnLodRefusal(int32 LODIndex) {
  return FString::Printf(TEXT("LOD %d has geometry of its own (imported or modelled, not generated), and generating LODs would replace "
                              "it: leave this mesh out, or send replaceImportedLods true"), LODIndex);
}

// A skeletal mesh gets the same chain as a static one: LOD i keeps 1/2^i of LOD 0's triangles, reduced from LOD 0 by
// the engine's skeletal mesh reduction, and is drawn below a screen size that halves at each step. LODs past the count
// and earlier generated LODs are replaced; the reduction keeps the skin weights and, asked to, the morph targets, so the mesh
// animates the same: a face stood still from LOD 1 on.
static bool ApplySkeletalLodsForMcp(USkeletalMesh *Mesh, int32 NumLODs, bool bReplaceImported, FString &OutError) {
  if (!Mesh->GetImportedModel() || Mesh->GetImportedModel()->LODModels.Num() == 0) {
    OutError = TEXT("has no source geometry to reduce");
    return false;
  }
  for (int32 LODIndex = 1; LODIndex < Mesh->GetLODNum() && !bReplaceImported; ++LODIndex) {
    const FSkeletalMeshLODInfo *Info = Mesh->GetLODInfo(LODIndex);
    if (Info && !Info->bHasBeenSimplified) {
      OutError = OwnLodRefusal(LODIndex);
      return false;
    }
  }
  const ITargetPlatform *Platform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
  Mesh->Modify();
#if MCP_SKIN_SOURCE_IS_MESH_DESCRIPTION // an object of its own for each LOD, which Modify() on the mesh does not record
  for (int32 LODIndex = 1; LODIndex < Mesh->GetLODNum(); ++LODIndex) Mesh->ModifyMeshDescription(LODIndex);
#endif
  FSkeletalMeshUpdateContext Context;
  Context.SkeletalMesh = Mesh;
  for (int32 LODIndex = Mesh->GetLODNum() - 1; LODIndex >= FMath::Max(NumLODs, 1); --LODIndex) {
    FLODUtilities::RemoveLOD(Context, LODIndex);
  }
  for (int32 LODIndex = 1; LODIndex < NumLODs; ++LODIndex) {
    if (!Mesh->GetLODInfo(LODIndex)) Mesh->AddLODInfo();
    FSkeletalMeshLODInfo *Info = Mesh->GetLODInfo(LODIndex);
    const float Keep = 1.0f / FMath::Pow(2.0f, static_cast<float>(LODIndex));
    Info->ReductionSettings.BaseLOD = 0;
    Info->ReductionSettings.TerminationCriterion = SMTC_NumOfTriangles;
    Info->ReductionSettings.NumOfTrianglesPercentage = Keep;
    Info->ReductionSettings.NumOfVertPercentage = Keep;
    Info->ReductionSettings.bRemapMorphTargets = Mesh->GetMorphTargets().Num() > 0;
    Info->ScreenSize = 0.6f * Keep;
    Info->bHasBeenSimplified = true;
    FLODUtilities::SimplifySkeletalMeshLOD(Context, LODIndex, Platform, false);
  }
  Mesh->PostEditChange();
  if (Mesh->GetLODNum() != FMath::Max(NumLODs, 1)) {
    OutError = FString::Printf(TEXT("ended with %d LODs (is the Skeletal Mesh Simplifier plugin enabled?)"), Mesh->GetLODNum());
    return false;
  }
  if (!McpSafeOperations::McpSafeAssetSave(Mesh)) {
    OutError = TEXT("has its LODs generated, but the save failed, so they are only in memory");
    return false;
  }
  return true;
}

// A processed mesh as the reply lists it: its path, its class and how many LODs it has now, read back from the mesh.
static TSharedPtr<FJsonObject> LodsOf(const FString &Path, const FString &Class, int32 LodCount) {
  TSharedPtr<FJsonObject> Info = MakeShared<FJsonObject>();
  Info->SetStringField(TEXT("assetPath"), Path);
  Info->SetStringField(TEXT("assetClass"), Class);
  Info->SetNumberField(TEXT("lodCountAfter"), LodCount);
  return Info;
}

bool UEngineWireSubsystem::HandleGenerateLODs(
    const FString &RequestId,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  // Support both landscapePath (single) and assetPaths (array)
  FString LandscapePath;
  Payload->TryGetStringField(TEXT("landscapePath"), LandscapePath);

  // Support both assetPath (single) and assetPaths (array)
  FString SingleAssetPath;
  Payload->TryGetStringField(TEXT("assetPath"), SingleAssetPath);

  const TArray<TSharedPtr<FJsonValue>> *AssetPathsArray = nullptr;
  if (!Payload->TryGetArrayField(TEXT("assetPaths"), AssetPathsArray)) {
    Payload->TryGetArrayField(TEXT("assets"), AssetPathsArray);
  }

  // lodCount is the contract name; the legacy numLODs used to override it when
  // both were sent, and now only fills in when lodCount is absent.
  int32 NumLODs = 4;
  if (!Payload->TryGetNumberField(TEXT("lodCount"), NumLODs)) {
    Payload->TryGetNumberField(TEXT("numLODs"), NumLODs);
  }
  NumLODs = FMath::Clamp(NumLODs, 1, 50);
  const bool bReplaceImported = GetJsonBoolField(Payload, TEXT("replaceImportedLods"), false);

  // Build list of paths to process
  TArray<FString> Paths;

  // Add landscape path if provided
  if (!LandscapePath.IsEmpty()) {
    // Validate landscape path
    FString SafePath = SanitizeProjectRelativePath(LandscapePath);
    if (SafePath.IsEmpty()) {
      SendAutomationError(RequestingSocket, RequestId,
                          McpPathRefusalMessage(TEXT("landscape path"), LandscapePath),
                          TEXT("SECURITY_VIOLATION"));
      return true;
    }
    Paths.Add(SafePath);
  }

  // Add single asset path if provided
  if (!SingleAssetPath.IsEmpty()) {
    FString SafePath = SanitizeProjectRelativePath(SingleAssetPath);
    if (SafePath.IsEmpty()) {
      SendAutomationError(RequestingSocket, RequestId,
                          McpPathRefusalMessage(TEXT("asset path"), SingleAssetPath),
                          TEXT("SECURITY_VIOLATION"));
      return true;
    }
    Paths.Add(SafePath);
  }

  // Add asset paths if provided
  if (AssetPathsArray) {
    for (const auto &Val : *AssetPathsArray) {
      if (Val.IsValid() && Val->Type == EJson::String) {
        FString SafePath = SanitizeProjectRelativePath(Val->AsString());
        if (!SafePath.IsEmpty()) {
          Paths.Add(SafePath);
        }
      }
    }
  }

  if (Paths.Num() == 0) {
    SendAutomationError(RequestingSocket, RequestId,
                        TEXT("landscapePath or assetPaths required"),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  // The reduction and the rebuild run on the CPU, so an editor that does not render (-nullrhi) builds LODs too: it
  // used to skip them and answer success ("LOD build skipped"), the meshes unchanged.
  int32 SuccessCount = 0;
  TArray<FString> NotFoundPaths;
  TArray<FString> NotMeshPaths;
  TArray<FString> EnginePaths;
  TArray<FString> FailedPaths;
  TArray<TSharedPtr<FJsonValue>> MeshDetails;
  // The gate checks the paths a request names under its declared parameters. The WebSocket bridge also takes the
  // legacy "assets" list, which it does not read as paths, so each mesh is held to the caller's paths here, before
  // it is changed: a refused save would leave the rebuild in memory.
  const auto Permits = [&FailedPaths](const FString &Path, const UObject *Asset) {
    if (McpCapabilityPrincipal::ActiveRequestPermitsPath(Asset->GetOutermost()->GetName())) return true;
    FailedPaths.Add(Path + TEXT(": outside the paths this caller may change, so it was not changed"));
    return false;
  };
  // ProcessAutomationRequest already runs on the game thread; wrapping this in AsyncTask(GameThread)
  // queued it behind the current dispatch cycle and the reply missed the 30-second timeout.
  for (const FString &Path : Paths) {
    McpHandlerUtils::TrimMeshSources(); // what the meshes before it left loaded
    const FString Low = McpLowMemory::Refusal(TEXT("The LOD build of ") + Path);
    if (!Low.IsEmpty()) {
      FailedPaths.Insert(Low, 0);
      break;
    }
    UObject *Obj = LoadObject<UObject>(nullptr, *Path);
    if (USkeletalMesh *Skeletal = Cast<USkeletalMesh>(Obj)) {
      FString Error;
      if (McpSafeOperations::IsEngineContentPackage(Skeletal->GetOutermost()->GetName())) {
        EnginePaths.Add(Path);
        continue;
      }
      if (!Permits(Path, Skeletal)) {
        continue;
      }
      const FMcpMeshHandOver Step(Skeletal, TEXT("generate LODs"));
      if (ApplySkeletalLodsForMcp(Skeletal, NumLODs, bReplaceImported, Error)) {
        ++SuccessCount;
        MeshDetails.Add(MakeShared<FJsonValueObject>(LodsOf(Path, Skeletal->GetClass()->GetName(), Skeletal->GetLODNum())));
      } else {
        FailedPaths.Add(Path + TEXT(": ") + Error);
      }
      continue;
    }
    UStaticMesh *Mesh = Cast<UStaticMesh>(Obj);
    if (!Mesh) {
      (Obj ? NotMeshPaths : NotFoundPaths).Add(Path);
      continue;
    }
    // Engine meshes are shared by every project on this engine and by the editor itself: the rebuild was saved into
    // the engine's own content.
    if (McpSafeOperations::IsEngineContentPackage(Mesh->GetOutermost()->GetName())) {
      EnginePaths.Add(Path);
      continue;
    }
    if (!Permits(Path, Mesh)) {
      continue;
    }
    const int32 Own = bReplaceImported ? INDEX_NONE : McpHandlerUtils::FirstLodWithOwnGeometry(*Mesh);
    if (Own != INDEX_NONE) {
      FailedPaths.Add(Path + TEXT(": ") + OwnLodRefusal(Own));
      continue;
    }
    SendProgressUpdate(RequestId, -1.0f,
        FString::Printf(TEXT("Processing LOD generation for: %s"), *Path), true);
    const FMcpMeshHandOver Step(Mesh, TEXT("generate LODs"));
    if (!McpHandlerUtils::ApplyProgressiveLods(Mesh, NumLODs)) {
      FailedPaths.Add(Path + TEXT(": has its LODs generated, but the save failed, so they are only in memory"));
      continue;
    }
    MeshDetails.Add(MakeShared<FJsonValueObject>(LodsOf(Path, Mesh->GetClass()->GetName(), Mesh->GetNumLODs())));
    ++SuccessCount;
  }

  // success reflects what actually happened: it used to be true even when no mesh was processed.
  const bool bSuccess = SuccessCount > 0;
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetNumberField(TEXT("processed"), SuccessCount);
  Resp->SetNumberField(TEXT("requested"), Paths.Num());
  Resp->SetNumberField(TEXT("lodCount"), NumLODs);
  Resp->SetArrayField(TEXT("meshes"), MeshDetails);
  if (NotFoundPaths.Num() > 0) {
    Resp->SetArrayField(TEXT("notFoundPaths"), McpHandlerUtils::ToJsonStringArray(NotFoundPaths));
    Resp->SetNumberField(TEXT("notFoundCount"), NotFoundPaths.Num());
  }
  if (NotMeshPaths.Num() > 0) {
    Resp->SetArrayField(TEXT("notMeshPaths"), McpHandlerUtils::ToJsonStringArray(NotMeshPaths));
    Resp->SetNumberField(TEXT("notMeshCount"), NotMeshPaths.Num());
  }
  if (FailedPaths.Num() > 0) {
    Resp->SetArrayField(TEXT("failed"), McpHandlerUtils::ToJsonStringArray(FailedPaths));
  }
  if (EnginePaths.Num() > 0) {
    Resp->SetArrayField(TEXT("engineContentPaths"), McpHandlerUtils::ToJsonStringArray(EnginePaths));
  }

  FString Message;
  FString ErrorCode;
  if (bSuccess) {
    Message = FString::Printf(TEXT("Generated LODs for %d mesh(es)"), SuccessCount);
    if (FailedPaths.Num() > 0) Message += FString::Printf(TEXT("; %d failed (failed)"), FailedPaths.Num());
  } else if (EnginePaths.Num() > 0 && NotFoundPaths.Num() == 0 && NotMeshPaths.Num() == 0 && FailedPaths.Num() == 0) {
    Message = TEXT("Engine content is not changed: duplicate the mesh into /Game and generate the LODs of the copy.");
    ErrorCode = TEXT("ENGINE_CONTENT");
  } else if (FailedPaths.Num() > 0) {
    Message = FString::Printf(TEXT("No LODs saved: %s"), *FString::Join(FailedPaths, TEXT("; ")));
    if (EnginePaths.Num() > 0) Message += FString::Printf(TEXT("; %d engine mesh(es) not changed (engineContentPaths)"), EnginePaths.Num());
    ErrorCode = TEXT("LOD_GENERATION_FAILED");
  } else if (NotMeshPaths.Num() == 0 && EnginePaths.Num() == 0) {
    Message = FString::Printf(TEXT("No assets found. %d path(s) not found."), NotFoundPaths.Num());
    ErrorCode = TEXT("ASSET_NOT_FOUND");
  } else if (NotFoundPaths.Num() == 0 && EnginePaths.Num() == 0) {
    Message = FString::Printf(TEXT("No static or skeletal meshes found. %d asset(s) are not meshes."), NotMeshPaths.Num());
    ErrorCode = TEXT("INVALID_ASSET_TYPE");
  } else {
    Message = FString::Printf(TEXT("No LODs generated. %d not found, %d not meshes, %d engine content."),
                              NotFoundPaths.Num(), NotMeshPaths.Num(), EnginePaths.Num());
    ErrorCode = TEXT("LOD_GENERATION_FAILED");
  }
  SendAutomationResponse(RequestingSocket, RequestId, bSuccess, Message, Resp, ErrorCode);

  return true;
}
