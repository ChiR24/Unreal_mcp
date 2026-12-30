// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"

#include "Dom/JsonObject.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Domains/AssetQuery/McpAssetQueryPrivate.h"
#include "Domains/AssetWorkflow/Analysis/McpAssetDiff.h"
#include "Domains/AssetWorkflow/Audit/McpAssetAudit.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"
#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraphHandlers.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphHandlers.h"
#include "Domains/AssetWorkflow/Localization/McpLocalizationCheck.h"
#include "Domains/AssetWorkflow/ImportCleanup/McpImportCleanup.h"
#include "Domains/AssetWorkflow/Materials/McpAssetMeshMats.h"
#include "Domains/AssetWorkflow/Materials/McpMaterialParent.h"
#include "Domains/AssetWorkflow/Rename/McpAssetRenameGuard.h"
#include "Foundation/Diagnostics/McpLowMemory.h"

// Handler shard headers.
#include "Domains/AssetWorkflow/DataAssets/McpDataAssets.h"
#include "Domains/AssetWorkflow/DataRegistries/McpDataRegistries.h"
#include "Domains/AssetWorkflow/Reimport/McpAssetReimport.h"
#include "Domains/AssetWorkflow/DataTables/McpAssetDataTableShared.h"
#include "Domains/AssetWorkflow/Enums/McpAssetEnumShared.h"
namespace McpStructProperty
{
    bool HandleStructPropertyAction(FString Action, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject>& OutResult);
}
// process_asset process=mesh_collision (Optimization/McpAssetMeshCollision.cpp).
namespace McpMeshCollision
{
    bool HandleSetMeshCollision(UEngineWireSubsystem* Bridge, const FString& RequestId,
                                const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}
// process_asset process=mesh_masks (Finish/McpMeshMasksHandler.cpp).
namespace McpMeshMasks
{
    bool HandleBakeMeshMasks(UEngineWireSubsystem* Bridge, const FString& RequestId,
                             const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}
// process_asset process=unload and reload (Optimization/McpAssetUnload.cpp).
namespace McpAssetUnload
{
    bool HandleUnload(UEngineWireSubsystem* Bridge, const FString& RequestId,
                      const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
    bool HandleReload(UEngineWireSubsystem* Bridge, const FString& RequestId,
                      const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}
// process_asset process=mesh_build (Optimization/McpAssetMeshBuild.cpp).
namespace McpMeshBuild
{
    bool HandleSetMeshBuildSettings(UEngineWireSubsystem* Bridge, const FString& RequestId,
                                    const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}
// export_mesh (Export/McpAssetMeshExport.cpp).
namespace McpMeshExport
{
    bool HandleExportMesh(UEngineWireSubsystem* Bridge, const FString& RequestId,
                          const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}

bool UEngineWireSubsystem::HandleAssetAction(
    const FString &RequestId, const FString &Action,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  FString Lower = Action.ToLower();

  // If the action is the generic "manage_asset" tool, resolve the concrete
  // action from the payload. This read `subAction` ONLY, but the native gateway
  // writes the concrete action to `action` (McpNativeGatewayValidation.cpp sets
  // Arguments["action"] = LegacyAction and never sets subAction), so every
  // native manage_asset call failed to promote, fell through this whole
  // dispatch table, and was answered by an unrelated domain further down the
  // chain — analyze_graph came back as "Unknown manage_sessions action".
  // GetPayloadSubAction is the repo's shared reader for exactly this: subAction
  // first, then action, normalized. It is already what the manage_asset routing
  // registration uses, so this makes the two agree.
  if (Lower == TEXT("manage_asset") && Payload.IsValid()) {
    const FString SubAction = McpConsolidatedActions::GetPayloadSubAction(Payload);
    if (!SubAction.IsEmpty() && SubAction != TEXT("manage_asset")) {
      Lower = SubAction;
    }
  }

  if (Lower.IsEmpty())
    return false;

  // Dispatch to specific handlers
  //
  // Leaf handlers that take an action parameter are passed `Lower`, never
  // `Action`. `Lower` is the RESOLVED concrete action; `Action` is still the
  // parent verb ("manage_asset") whenever the gateway dispatched by tool name.
  // Seventeen of these passed `Action`, so each leaf re-checked its own name,
  // saw "manage_asset", and DECLINED the request it had just been selected for
  // — after which the request fell through to whatever catch-all claimed it
  // next (analyze_graph was answered by manage_sessions, then by
  // manage_level_structure). Selection and hand-off must use the same string.

  // Asset Operations
  if (Lower == TEXT("import") || Lower == TEXT("import_megascans_asset") || Lower == TEXT("reimport")) {
    const FString Low = McpLowMemory::Refusal(TEXT("The import"));
    if (!Low.IsEmpty()) {
      SendAutomationError(RequestingSocket, RequestId, Low, TEXT("MEMORY_PRESSURE"));
      return true;
    }
  }
  if (Lower == TEXT("import"))
    return HandleImportAsset(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("reimport"))
    return McpAssetReimport::Handle(*this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("list_content_sources"))
    return HandleListContentSources(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("migrate_assets"))
    return HandleMigrateAssets(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("list_fab_downloads"))
    return HandleListFabDownloads(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("list_fab_library"))
    return HandleListFabLibrary(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("download_fab_asset"))
    return HandleDownloadFabAsset(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("add_fab_asset_to_project"))
    return HandleAddFabAssetToProject(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("search_fab_listings"))
    return HandleSearchFabListings(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("get_fab_listing_details"))
    return HandleGetFabListingDetails(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("get_fab_import_status"))
    return HandleGetFabImportStatus(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("cancel_fab_import"))
    return HandleCancelFabImport(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("list_megascans_library"))
    return HandleListMegascansLibrary(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("import_megascans_asset"))
    return HandleImportMegascansAsset(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("duplicate") || Lower == TEXT("duplicate_asset"))
    return HandleDuplicateAsset(RequestId, Payload, RequestingSocket);
  // A move is a rename to another folder.
  if (Lower == TEXT("rename") || Lower == TEXT("rename_asset") || Lower == TEXT("move") || Lower == TEXT("move_asset"))
    return HandleRenameAsset(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("delete") || Lower == TEXT("delete_asset") || Lower == TEXT("delete_assets"))
    return HandleDeleteAssets(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("create_folder"))
    return HandleCreateFolder(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("create_render_target"))
    return HandleManageTextureAction(RequestId, TEXT("manage_texture"), Payload, RequestingSocket);
  if (Lower == TEXT("get_dependencies"))
    return HandleGetDependencies(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("get_asset_graph"))
    return HandleGetAssetGraph(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("set_tags"))
    return HandleSetTags(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("set_metadata"))
    return HandleSetMetadata(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("get_metadata"))
    return HandleGetMetadata(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("validate"))
    return HandleValidateAsset(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("list"))
    return HandleListAssets(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("generate_report"))
    return HandleGenerateReport(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("audit_project"))
    return McpAssetAudit::HandleAuditProject(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("audit_localization"))
    return McpLocalizationCheck::HandleAudit(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("audit_import"))
    return McpImportCleanup::HandleAuditImport(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("clean_import"))
    return McpImportCleanup::HandleCleanImport(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("diff_asset"))
    return McpAssetDiff::HandleDiffAsset(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("export_graph_ir"))
    return McpGraphIr::HandleExport(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("diff_graph_ir"))
    return McpGraphIr::HandleDiff(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("apply_graph_ir"))
    return McpGraphIr::HandleApply(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("simplify_blueprint_graph"))
    return McpBlueprintEGraph::HandleSimplify(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("simplify_material_graph"))
    return McpMaterialEGraph::HandleSimplify(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("calibrate_material_costs"))
    return McpMaterialEGraph::HandleCalibrate(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("share_material_parents"))
    return McpMaterialEGraph::HandleShareParents(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("find_equivalent_materials"))
    return McpMaterialEGraph::HandleFindEquivalent(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("suggest_material_functions"))
    return McpMaterialEGraph::HandleSuggestFunctions(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("create_thumbnail") || Lower == TEXT("generate_thumbnail"))
    return HandleGenerateThumbnail(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("add_material_parameter"))
    return HandleAddMaterialParameter(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("list_instances"))
    return HandleListMaterialInstances(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("reset_instance_parameters"))
    return HandleResetInstanceParameters(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("reparent_instance"))
    return McpMaterialParent::HandleSetParent(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("exists"))
    return HandleDoesAssetExist(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("get_material_stats"))
    return HandleGetMaterialStats(RequestId, Payload, RequestingSocket);

  // Asset registry queries
  if (Lower == TEXT("search_assets"))
    return McpAssetQueryHandlers::HandleSearchAssets(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("find_text"))
    return McpAssetQueryHandlers::HandleFindText(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("thumbnail_sheet"))
    return McpAssetQueryHandlers::HandleThumbnailSheet(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("preview_asset"))
    return McpAssetQueryHandlers::HandlePreviewAsset(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("caption_assets"))
    return McpAssetQueryHandlers::HandleCaptionAssets(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("find_assets_like"))
    return McpAssetQueryHandlers::HandleFindAssetsLike(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("create_data_asset"))
    return McpDataAssets::HandleCreate(this, RequestId, Payload, RequestingSocket);
  if (McpDataRegistries::Handle(this, RequestId, Lower, Payload, RequestingSocket))
    return true;

  // Bulk Operations
  if (Lower == TEXT("fixup_redirectors"))
    return HandleFixupRedirectors(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("refresh_blueprints"))
    return McpAssetRename::HandleRefreshBlueprints(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("unload_assets"))
    return McpAssetUnload::HandleUnload(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("reload_assets"))
    return McpAssetUnload::HandleReload(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("bulk_rename"))
    return HandleBulkRenameAssets(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("bulk_delete"))
    return HandleBulkDeleteAssets(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("generate_lods"))
    return HandleGenerateLODs(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("nanite_rebuild_mesh"))
    return HandleNaniteRebuildMesh(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("set_mesh_materials"))
    return McpMeshMaterials::HandleSetMeshMaterials(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("set_mesh_collision"))
    return McpMeshCollision::HandleSetMeshCollision(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("bake_mesh_masks"))
    return McpMeshMasks::HandleBakeMeshMasks(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("set_mesh_build_settings"))
    return McpMeshBuild::HandleSetMeshBuildSettings(this, RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("export_mesh"))
    return McpMeshExport::HandleExportMesh(this, RequestId, Payload, RequestingSocket);

  // Source Control
  if (Lower == TEXT("source_control_checkout"))
    return HandleSourceControlCheckout(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("source_control_submit"))
    return HandleSourceControlSubmit(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("get_source_control_state"))
    return HandleGetSourceControlState(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("source_control_enable"))
    return HandleSourceControlEnable(RequestId, Payload, RequestingSocket);
  if (Lower == TEXT("source_control_init") ||
      Lower == TEXT("source_control_commit_all"))
    return HandleSourceControlRepo(RequestId, Lower, Payload, RequestingSocket);

  // Graph & Analysis
  if (Lower == TEXT("analyze_graph"))
    return HandleAnalyzeGraph(RequestId, Payload, RequestingSocket);
  // Assets by asset-registry tag (actor tags are control_actor find_by_tag).
  if (Lower == TEXT("find_by_tag"))
    return McpAssetQueryHandlers::HandleFindByMetadataTag(this, RequestId, Payload, RequestingSocket);

  // Struct, DataTable and enum authoring, in this order. Each handler tests the name itself and returns false, sending
  // nothing, for one it does not own.
  if (HandleStructAction(RequestId, Lower, Payload, RequestingSocket))
    return true;

  // The struct-ecosystem handlers (DataTable, Enum, FInstancedStruct) report a
  // failure inside Result: an `error` field, or `success: false`. Lift it to the
  // envelope with its message and machine code. Enums and instanced structs
  // used to answer every call with success=true, so "Enum not found" and a
  // refused delete both read as successes.
  auto SendInBandResult = [&](const TSharedPtr<FJsonObject>& Result, const TCHAR* DoneMessage)
  {
    FString Err, ErrCode, Message;
    bool bInnerSuccess = true;
    const bool bOk = !(Result.IsValid() &&
                       ((Result->TryGetBoolField(TEXT("success"), bInnerSuccess) && !bInnerSuccess) ||
                        (Result->TryGetStringField(TEXT("error"), Err) && !Err.IsEmpty())));
    if (!bOk)
    {
      Result->TryGetStringField(TEXT("errorCode"), ErrCode);
      Result->TryGetStringField(TEXT("message"), Message);
      if (ErrCode.IsEmpty()) { ErrCode = Err; }
      if (Message.IsEmpty()) { Message = Err.IsEmpty() ? ErrCode : Err; }
    }
    SendAutomationResponse(RequestingSocket, RequestId, bOk, bOk ? FString(DoneMessage) : Message, Result, ErrCode);
  };

  // DataTable
  {
    TSharedPtr<FJsonObject> Result;
    if (HandleDataTableAction(Lower, Payload, Result))
    {
      SendInBandResult(Result, TEXT("DataTable action completed"));
      return true;
    }
  }

  // Struct ecosystem — Enum
  {
    TSharedPtr<FJsonObject> Result;
    if (HandleEnumAction(Lower, Payload, Result))
    {
      SendInBandResult(Result, TEXT("Enum action completed"));
      return true;
    }
  }

  // Struct ecosystem — FInstancedStruct. Its handler checks assetPath and propertyName before it looks at the action
  // and answers every call, so the two names are tested here.
  if (Lower == TEXT("get_instanced_struct_property") || Lower == TEXT("set_instanced_struct_property"))
  {
    TSharedPtr<FJsonObject> Result;
    if (McpStructProperty::HandleStructPropertyAction(Lower, Payload, Result))
    {
      SendInBandResult(Result, TEXT("FInstancedStruct property action completed"));
      return true;
    }
    return false;
  }

  return false;
}

