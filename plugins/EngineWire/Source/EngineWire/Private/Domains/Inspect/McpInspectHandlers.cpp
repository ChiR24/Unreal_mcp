#include "Domains/Inspect/Rendering/McpRenderingAudit.h"
#include "Domains/Inspect/McpInspectShared.h"
#include "Domains/Inspect/Flicker/McpFlicker.h"
#include "Domains/Inspect/Look/McpLookHandlers.h"
#include "Domains/Inspect/Store/McpStoreShots.h"
#include "Domains/Inspect/Style/McpStyleOutliers.h"
#include "Domains/Inspect/View/McpInspectViewSheet.h"
#include "Domains/Inspect/World/McpWorldGraph.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Domains/ConsoleCommand/McpConsolePrivate.h"
#include "Domains/Debug/Explain/McpExplain.h"
#include "Domains/Debug/Logpoints/McpLogpoints.h"
#include "Domains/Perception/McpPerception.h"
#include "Foundation/Reflect/McpEngineRoles.h"

bool UEngineWireSubsystem::HandleInspectAction(
    const FString &RequestId, const FString &Action,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    if (!Payload.IsValid())
    {
        SendAutomationError(RequestingSocket, RequestId,
                            TEXT("inspect payload missing"),
                            TEXT("INVALID_PAYLOAD"));
        return true;
    }

    FString SubAction;
    Payload->TryGetStringField(TEXT("action"), SubAction);
    const FString LowerSubAction = SubAction.ToLower();

    const bool bIsGlobalAction =
        LowerSubAction.Equals(TEXT("get_project_settings")) ||
        LowerSubAction.Equals(TEXT("get_editor_settings")) ||
        LowerSubAction.Equals(TEXT("get_world_settings")) ||
        LowerSubAction.Equals(TEXT("get_viewport_info")) ||
        LowerSubAction.Equals(TEXT("get_selected_actors")) ||
        LowerSubAction.Equals(TEXT("get_scene_stats")) ||
        LowerSubAction.Equals(TEXT("get_performance_stats")) ||
        LowerSubAction.Equals(TEXT("get_memory_stats")) ||
        LowerSubAction.Equals(TEXT("inspect_class")) ||
        LowerSubAction.Equals(TEXT("runtime_report")) ||
        LowerSubAction.Equals(TEXT("pie_report"));

    // get_metadata / export / get_bounding_box used to forward to control_actor
    // and came back message-only; this domain answers them below.
    const bool bIsActorAction =
        LowerSubAction.Equals(TEXT("get_components")) ||
        LowerSubAction.Equals(TEXT("get_component_property")) ||
        LowerSubAction.Equals(TEXT("set_component_property")) ||
        LowerSubAction.Equals(TEXT("add_tag")) ||
        LowerSubAction.Equals(TEXT("create_snapshot")) ||
        LowerSubAction.Equals(TEXT("restore_snapshot")) ||
        LowerSubAction.Equals(TEXT("delete_object")) ||
        LowerSubAction.Equals(TEXT("set_property")) ||
        LowerSubAction.Equals(TEXT("get_property"));

    // Inspection-owned actions: answered here instead of control_actor or the
    // generic object path (each lives in its own Inspection/*.cpp).
    if (LowerSubAction.Equals(TEXT("get_level_details")))
    {
        return McpInspectHandlers::HandleInspectLevelDetailsAction(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("describe_engine_roles")))
    {
        FString Domain;
        Payload->TryGetStringField(TEXT("domain"), Domain);
        const TSharedRef<FJsonObject> Roles = McpEngineRoles::Describe(Domain);
        SendAutomationResponse(RequestingSocket, RequestId, true,
                               FString::Printf(TEXT("%d of %d engine roles resolve on this engine"),
                                               static_cast<int32>(Roles->GetNumberField(TEXT("resolved"))),
                                               static_cast<int32>(Roles->GetNumberField(TEXT("count")))),
                               Roles, FString());
        return true;
    }
    if (LowerSubAction.Equals(TEXT("query_world")))
    {
        return McpWorldGraph::Handle(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("audit_style")))
    {
        return McpStyleOutliers::HandleAuditStyle(this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("get_blueprint_details")))
    {
        return McpInspectHandlers::HandleInspectBlueprintDetailsAction(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("get_component_details")))
    {
        return McpInspectHandlers::HandleInspectComponentDetailsAction(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("raycast_mesh")))
    {
        return McpInspectHandlers::HandleInspectRaycastMeshAction(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("raycast_world")))
    {
        return McpInspectHandlers::HandleInspectRaycastWorldAction(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("check_mesh")))
    {
        return McpInspectHandlers::HandleInspectMeshCheckAction(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("describe_view")))
    {
        return McpInspectHandlers::HandleInspectViewContentsAction(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("capture_views")))
    {
        return McpInspectHandlers::HandleInspectCaptureViewsAction(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("analyze_view")))
    {
        return McpPerception::HandleAnalyzeView(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("contact_sheet")))
    {
        return McpPerception::HandleContactSheet(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("audit_materials")))
    {
        return McpPerception::HandleAuditMaterials(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("audit_rendering")))
    {
        return McpRenderingAudit::Handle(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("get_editor_focus")))
    {
        return McpInspectHandlers::HandleInspectEditorFocusAction(*this, RequestId, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("get_frame_cost")))
    {
        return McpInspectHandlers::HandleInspectFrameCostAction(*this, RequestId, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("get_console_variables")))
    {
        return McpConsoleVariables::HandleGet(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.StartsWith(TEXT("explain_")))
    {
        return McpExplain::Handle(*this, RequestId, LowerSubAction, Payload, RequestingSocket);
    }
    if (LowerSubAction.EndsWith(TEXT("_logpoints")))
    {
        return McpLogpoints::Handle(*this, RequestId, LowerSubAction, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("changes_since")))
    {
        return McpChangeJournal::HandleChangesSince(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("capture_passes")))
    {
        return McpInspectHandlers::HandleInspectCapturePassesAction(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("capture_look")))
    {
        return McpLook::HandleCaptureLook(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("diff_look")))
    {
        return McpLook::HandleDiffLook(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("compare_images")))
    {
        return McpLook::HandleCompareImages(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("delete_look")))
    {
        return McpLook::HandleDeleteLook(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("find_flicker")))
    {
        return McpFlicker::Handle(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("compile_store_shots")))
    {
        return McpStoreShots::HandleCompile(*this, RequestId, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("audit_store_shots")))
    {
        return McpStoreShots::HandleAudit(*this, RequestId, Payload, RequestingSocket);
    }
    // control_actor's list (which takes list_objects as a name), find_by_class and find_by_tag: one implementation, and
    // its replies. inspect answered its own, with other rows and without list's filters.
    if (LowerSubAction.Equals(TEXT("list_objects")) || LowerSubAction.Equals(TEXT("find_by_class")) ||
        LowerSubAction.Equals(TEXT("find_by_tag")))
    {
        return HandleControlActorAction(RequestId, TEXT("control_actor"), Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("get_bounding_box")) ||
        LowerSubAction.Equals(TEXT("get_metadata")) ||
        LowerSubAction.Equals(TEXT("export")))
    {
        return McpInspectHandlers::HandleInspectActorQueryAction(*this, RequestId, LowerSubAction, Payload, RequestingSocket);
    }
    if (LowerSubAction.Equals(TEXT("get_components")))
    {
        // A Blueprint target (blueprintPath, or an objectPath that loads as a
        // Blueprint asset) is answered from the SCS + CDO; world actors keep
        // the control_actor route below.
        FString BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
        const FString ActorAlias = McpGetFirstStringField(Payload, {TEXT("actorName"), TEXT("name"), TEXT("objectPath")});
        if (BlueprintPath.IsEmpty() && ActorAlias.StartsWith(TEXT("/")))
        {
            if (UBlueprint *AsBlueprint = Cast<UBlueprint>(McpHandlerUtils::ResolveObjectFromPath(ActorAlias)))
            {
                BlueprintPath = AsBlueprint->GetPathName();
            }
        }
        if (!BlueprintPath.IsEmpty())
        {
            return McpInspectHandlers::HandleInspectBlueprintComponentsAction(*this, RequestId, BlueprintPath, Payload, RequestingSocket);
        }
    }

    if (bIsActorAction)
    {
        FString ActorAlias;
        Payload->TryGetStringField(TEXT("actorName"), ActorAlias);
        ActorAlias.TrimStartAndEndInline();
        if (ActorAlias.IsEmpty())
        {
            Payload->TryGetStringField(TEXT("name"), ActorAlias);
            ActorAlias.TrimStartAndEndInline();
        }
        if (ActorAlias.IsEmpty())
        {
            Payload->TryGetStringField(TEXT("objectPath"), ActorAlias);
            ActorAlias.TrimStartAndEndInline();
        }
        if (!ActorAlias.IsEmpty())
        {
            Payload->SetStringField(TEXT("actorName"), ActorAlias);
        }

        if (LowerSubAction.Equals(TEXT("get_property")) || LowerSubAction.Equals(TEXT("set_property")))
        {
            FString ObjectPath;
            FString BlueprintPath;
            Payload->TryGetStringField(TEXT("objectPath"), ObjectPath);
            Payload->TryGetStringField(TEXT("blueprintPath"), BlueprintPath);
            if (ObjectPath.IsEmpty() && BlueprintPath.IsEmpty() && !ActorAlias.IsEmpty())
            {
                Payload->SetStringField(TEXT("objectPath"), ActorAlias);
            }
        }
        else if (LowerSubAction.Equals(TEXT("delete_object")))
        {
            Payload->SetStringField(TEXT("action"), TEXT("delete"));
        }

        return HandleControlActorAction(RequestId, TEXT("control_actor"), Payload, RequestingSocket);
    }

    if (LowerSubAction.Equals(TEXT("inspect_cdo")))
    {
        return HandleInspectCdoAction(RequestId, Payload, RequestingSocket);
    }

    if (LowerSubAction.Equals(TEXT("inspect_struct")))
    {
        return McpInspectHandlers::HandleInspectStructAction(*this, RequestId, Payload, RequestingSocket);
    }

    if (bIsGlobalAction)
    {
        return McpInspectHandlers::HandleInspectGlobalAction(
            *this, RequestId, SubAction, LowerSubAction, Payload, RequestingSocket);
    }

    const FString ObjectPath = McpGetFirstStringField(
        Payload, {TEXT("objectPath"), TEXT("actorName"), TEXT("name")});
    if (ObjectPath.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId,
                            TEXT("objectPath, actorName or name required"),
                            TEXT("INVALID_ARGUMENT"));
        return true;
    }

    return McpInspectHandlers::HandleInspectObjectAction(
        *this, RequestId, ObjectPath, Payload, RequestingSocket);
}
