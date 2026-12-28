#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EngineWireSubsystem.h"
#include "Domains/AnimationAuthoring/McpAnimSupport.h"
#include "Core/Subsystem/EngineWireSubsystemResponseSanitization.h"
#include "Foundation/Blueprint/McpBlueprintUndoStep.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"


static TSharedPtr<FJsonObject> HandleAnimationAuthoringRequest(const TSharedPtr<FJsonObject>& Params)
{
    using namespace McpAnimationAuthoring;
    TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
    FString SubAction = GetJsonStringField(Params, TEXT("subAction"), TEXT(""));
    // Every authoring record advertises a typed alias (animationPath,
    // sequencePath, montagePath, blendSpacePath, aimOffsetPath, ...) next to
    // assetPath, but the leaf handlers read only assetPath; honour the aliases
    // here so the documented calls work.
    // Where animationPath is an input of its own -- the sample or segment to
    // add -- it is never the target: copying it into assetPath made
    // add_aim_offset_sample load the sample as the aim offset, and
    // add_montage_slot with montagePath + animationPath edit the sequence.
    const bool bAnimationIsInput = SubAction == TEXT("add_aim_offset_sample") || SubAction == TEXT("add_blend_sample") ||
        SubAction == TEXT("add_montage_slot") || SubAction == TEXT("create_montage");
    if (Params.IsValid() && GetJsonStringField(Params, TEXT("assetPath"), TEXT("")).IsEmpty())
    {
        static const TCHAR* const AliasKeys[] = {
            TEXT("sequencePath"), TEXT("montagePath"),
            TEXT("blendSpacePath"), TEXT("aimOffsetPath"), TEXT("animBlueprintPath"),
            TEXT("controlRigPath"), TEXT("ikRigPath"), TEXT("retargeterPath"), TEXT("animationPath")};
        for (const TCHAR* Key : AliasKeys)
        {
            if (bAnimationIsInput && FCString::Strcmp(Key, TEXT("animationPath")) == 0)
            {
                continue;
            }
            const FString Alias = GetJsonStringField(Params, Key, TEXT(""));
            if (!Alias.IsEmpty())
            {
                Params->SetStringField(TEXT("assetPath"), Alias);
                break;
            }
        }
    }

    // One undo step for an edit of an Animation Blueprint's graphs, whose handlers open none; the edits of a sequence, a
    // montage or a blend space keep their own.
    static const TSet<FString> GraphEdits = {
        TEXT("create_state_machine"), TEXT("add_state_machine"), TEXT("add_state"), TEXT("add_transition"), TEXT("delete_transition"), TEXT("set_transition_rules"),
        TEXT("add_blend_node"), TEXT("add_cached_pose"), TEXT("add_slot_node"), TEXT("add_layered_blend_per_bone"), TEXT("set_anim_graph_node_value")};
    FString Normalized, LoadError;
    const FMcpBlueprintHandOver Step(
        GraphEdits.Contains(SubAction) ? LoadBlueprintAsset(GetJsonStringField(Params, TEXT("blueprintPath")), Normalized, LoadError) : nullptr, SubAction);

    // Each handler answers the sub-actions it owns and returns null for the rest; asked in this order.
    using FAuthoringHandler = TSharedPtr<FJsonObject> (*)(const FString&, const TSharedPtr<FJsonObject>&, TSharedPtr<FJsonObject>);
    static const FAuthoringHandler Handlers[] = {
        &HandleSequenceAssetActions, &HandleSequenceTrackActions, &HandleSequenceEventActions, &HandleSequenceSettingsActions,
        &HandleMontageAssetActions, &HandleMontageNotifyBlendActions, &HandleBlendSpaceAssetActions, &HandleBlendSpaceSampleActions,
        &HandleAimOffsetActions, &HandleBlueprintAssetActions, &HandleBlueprintStateMachineActions, &HandleBlueprintStateTransitionActions,
        &HandleBlueprintTransitionRuleActions, &HandleBlueprintBlendNodeActions, &HandleBlueprintSlotLayerActions, &HandleBlueprintNodeValueActions,
        &HandleControlRigActions, &HandleIKRigActions, &HandleIKRetargetActions, &HandleAnimationInfoActions};
    for (const FAuthoringHandler Handler : Handlers)
    {
        if (TSharedPtr<FJsonObject> Result = Handler(SubAction, Params, Response))
        {
            return Result;
        }
    }

    Response->SetBoolField(TEXT("success"), false);
    Response->SetStringField(TEXT("error"), FString::Printf(TEXT("Unknown animation authoring action: %s"), *SubAction));
    Response->SetStringField(TEXT("errorCode"), TEXT("UNKNOWN_ACTION"));
    return Response;
}

bool UEngineWireSubsystem::HandleManageAnimationAuthoringAction(
    const FString& RequestId, const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    TSharedPtr<FJsonObject> Result = HandleAnimationAuthoringRequest(Payload);

    // Send response
    if (Result.IsValid())
    {
        bool bSuccess = Result->HasField(TEXT("success")) && GetJsonBoolField(Result, TEXT("success"));
        FString Message = GetJsonStringField(Result, TEXT("message"), TEXT(""));

        if (bSuccess)
        {
            SendAutomationResponse(RequestingSocket, RequestId, true, Message, Result);
        }
        else
        {
            FString Error = GetJsonStringField(Result, TEXT("error"), TEXT("Unknown error"));
            FString ErrorCode = GetJsonStringField(Result, TEXT("errorCode"), TEXT("ANIMATION_AUTHORING_ERROR"));
            // SendAutomationError carries only a message and a code, so every
            // field a failing authoring handler had already gathered -- the
            // states that DO exist, the animation paths that failed to load,
            // the candidate names it tried -- was built and then thrown away.
            // SendAutomationResponse keeps the payload, and the gateway
            // republishes it as typedError.unrealDetail. Its one other job,
            // the Warning that put every authoring failure in the editor log,
            // has no equivalent in SendAutomationResponse, so it is kept here.
            UE_LOG(
                LogEngineWireSubsystem,
                Warning,
                TEXT("Automation request failed (%s): %s"),
                *ErrorCode,
                *EngineWireSubsystemResponse::SanitizeForLog(Error));
            SendAutomationResponse(RequestingSocket, RequestId, false, Error, Result, ErrorCode);
        }
        return true;
    }

    SendAutomationError(RequestingSocket, RequestId, TEXT("Failed to process animation authoring action"), TEXT("PROCESSING_FAILED"));
    return true;
}
