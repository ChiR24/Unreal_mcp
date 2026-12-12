#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Domains/SystemControl/Ledger/McpLedgerHandlers.h"
#include "Domains/SystemControl/Results/McpQueryResultHandler.h"
#include "Domains/SystemControl/Reprove/McpReprove.h"
#include "Domains/SystemControl/Reload/McpReloadOracle.h"
#include "Core/Swarm/McpSwarm.h"

#include "Dom/JsonObject.h"
#include "Domains/Scripts/McpRecipeInduce.h"
#include "Domains/Scripts/McpRecipes.h"
#include "Domains/Scripts/McpScript.h"
#include "EngineWireSubsystem.h"
#include "Domains/SystemControl/SaveGames/McpSaveGameAudit.h"
#include "Domains/SystemControl/Python/McpPythonCoverage.h"
#include "Domains/Debug/WriteContracts/McpWriteContractsHandlers.h"

bool UEngineWireSubsystem::HandleSystemControlAction(
    const FString &RequestId, const FString &Action,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  // subAction FIRST, `action` only as the fallback — the same priority the
  // pre-queue gate's McpHandlerUtils::NormalizeAction uses. This domain reaches
  // execute_python, so a dispatcher that read `action` while the gate read
  // `subAction` let a read-scoped caller buy in-process code execution.
  // AuthorizeAutomationRequest already refuses a payload whose two fields
  // disagree; resolving them in the gate's own order means this handler cannot
  // diverge even if that guard is ever bypassed.
  FString SubAction;
  if (Payload.IsValid()) {
    if (!Payload->TryGetStringField(TEXT("subAction"), SubAction) || SubAction.IsEmpty()) {
      Payload->TryGetStringField(TEXT("action"), SubAction);
    }
  }

  const FString Lower = SubAction.ToLower();
  const bool bInsightsAction =
      Lower == TEXT("start_session") ||
      Lower == TEXT("start_unreal_insights") ||
      Lower == TEXT("capture_insights_trace") ||
      Lower == TEXT("get_trace_status") ||
      Lower == TEXT("pause_session") ||
      Lower == TEXT("resume_session") ||
      Lower == TEXT("stop_session") ||
      Lower == TEXT("write_snapshot") ||
      Lower == TEXT("send_snapshot") ||
      Lower == TEXT("analyze_trace") ||
      Lower == TEXT("analyze_crashes");
  const bool bLogSubscriptionAction =
      Lower == TEXT("subscribe") || Lower == TEXT("unsubscribe") ||
      Lower == TEXT("read_log");
  // system_control publishes console_command and execute_command: both go to the console command handler.
  const bool bConsoleAction =
      Lower == TEXT("console_command") || Lower == TEXT("execute_command");
  const bool bPluginAction = Lower == TEXT("list_plugins") ||
                             Lower == TEXT("enable_plugin") ||
                             Lower == TEXT("disable_plugin");

  if (!Payload.IsValid()) {
    SendAutomationError(RequestingSocket, RequestId,
                        TEXT("System control payload missing"),
                        TEXT("INVALID_PAYLOAD"));
    return true;
  }

  if (bConsoleAction) {
    return HandleConsoleCommandAction(RequestId, TEXT("console_command"), Payload, RequestingSocket);
  }

  if (bPluginAction) {
    return McpSystemControlHandlers::HandleManagePlugins(this, RequestId, Lower,
                                                         Payload, RequestingSocket);
  }
  if (Lower == TEXT("get_plugin_info")) {
    return McpSystemControlHandlers::HandlePluginInfo(this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("create_plugin")) {
    return McpSystemControlHandlers::HandleCreatePlugin(this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("remove_plugin")) {
    return McpSystemControlHandlers::HandleRemovePlugin(this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("list_game_features") || Lower == TEXT("set_game_feature_active")) {
    return McpSystemControlHandlers::HandleGameFeatures(this, RequestId, Lower, Payload, RequestingSocket);
  }

  if (bInsightsAction) {
    return HandleInsightsAction(RequestId, TEXT("manage_insights"), Payload,
                                RequestingSocket);
  }
  if (bLogSubscriptionAction) {
    return HandleLogAction(RequestId, TEXT("manage_logs"), Payload,
                           RequestingSocket);
  }
  if (Lower == TEXT("list_output_files")) {
    return McpSystemControlHandlers::HandleListOutputFiles(this, RequestId, Payload,
                                                           RequestingSocket);
  }
  if (Lower == TEXT("read_output_file")) {
    return McpSystemControlHandlers::HandleReadOutputFile(this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("delete_output_file")) {
    return McpSystemControlHandlers::HandleDeleteOutputFile(this, RequestId, Payload,
                                                            RequestingSocket);
  }
  if (Lower == TEXT("list_save_games")) {
    return McpSystemControlHandlers::HandleListSaveGames(this, RequestId, Payload,
                                                         RequestingSocket);
  }
  if (Lower == TEXT("audit_save_games")) {
    return McpSaveGameAudit::Handle(this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("edit_save_game")) {
    return McpSystemControlHandlers::HandleEditSaveGame(this, RequestId, Payload,
                                                        RequestingSocket);
  }
  if (Lower == TEXT("validate_assets")) {
    return McpSystemControlHandlers::HandleValidateAssets(
        this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("create_cpp_class")) {
    return McpSystemControlHandlers::HandleCreateCppClass(this, RequestId, Payload,
                                                          RequestingSocket);
  }
  if (Lower == TEXT("edit_cpp_class")) {
    return McpSystemControlHandlers::HandleEditCppClass(this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("list_cpp_classes")) {
    return McpSystemControlHandlers::HandleListCppClasses(this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("read_cpp_class")) {
    return McpSystemControlHandlers::HandleReadCppClass(this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("remove_cpp_class")) {
    return McpSystemControlHandlers::HandleRemoveCppClass(this, RequestId, Payload,
                                                          RequestingSocket);
  }
  if (Lower == TEXT("run_ubt")) {
    return McpSystemControlHandlers::HandleRunUbt(this, RequestId, Payload,
                                                  RequestingSocket);
  }
  if (Lower == TEXT("package_project")) {
    return McpSystemControlHandlers::HandlePackageProject(
        this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("package_status")) {
    return McpSystemControlHandlers::HandlePackageStatus(
        this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("remove_build_output")) {
    return McpSystemControlHandlers::HandleRemoveBuildOutput(this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("launch_build")) {
    return McpSystemControlHandlers::HandleLaunchBuild(
        this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("bundle_pipeline_cache")) {
    return McpSystemControlHandlers::HandleBundlePipelineCache(this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("run_tests")) {
    return McpSystemControlHandlers::HandleRunTests(this, RequestId, Payload,
                                                    RequestingSocket);
  }
  if (Lower == TEXT("execute_python")) {
    return McpSystemControlHandlers::HandleExecutePython(
        this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("mine_write_contracts")) {
    return McpWriteContracts::HandleMine(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("list_write_contracts")) {
    return McpWriteContracts::HandleList(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("snapshot_objects")) {
    return McpWriteContracts::HandleSnapshot(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("list_capability_gaps")) {
    return McpPythonCoverage::HandleListGaps(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("run_script")) {
    return McpScript::HandleRunScript(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("save_recipe")) {
    return McpRecipes::HandleSave(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("run_recipe")) {
    return McpRecipes::HandleRun(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("list_recipes")) {
    return McpRecipes::HandleList(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("lease")) {
    return McpSwarm::HandleLease(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("agent_changes")) {
    return McpSwarm::HandleAgents(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("rollback_agent")) {
    return McpSwarm::HandleRollback(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("branch")) {
    return McpSwarm::HandleBranch(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("check_reload")) {
    return McpReloadOracle::Handle(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("reprove")) {
    return McpReprove::Handle(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("verify_ledger")) {
    return McpLedgerHandlers::HandleVerify(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("prove_ledger")) {
    return McpLedgerHandlers::HandleProve(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("read_ledger")) {
    return McpLedgerHandlers::HandleRead(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("query_result")) {
    return McpQueryResult::Handle(*this, RequestId, Payload, RequestingSocket);
  }
  if (Lower == TEXT("propose_recipe")) {
    return McpRecipeInduce::HandlePropose(*this, RequestId, Payload, RequestingSocket);
  }

  return false;
}
