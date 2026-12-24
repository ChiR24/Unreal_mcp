#include "Domains/AssetWorkflow/Structs/McpAssetStructsShared.h"


bool HandleStructMemberEditActions(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Action, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    const FString Lower = Action.ToLower();

    if (Lower == TEXT("reorder_struct_members"))
    {
        FString StructPath = GetJsonStringField(Payload, TEXT("structPath"));
        FString RelativeToStr = GetJsonStringField(Payload, TEXT("relativeTo"));
        FString Position = GetJsonStringField(Payload, TEXT("position"));
        bool bSave = GetJsonBoolField(Payload, TEXT("save"), true);

        UUserDefinedStruct* S = LoadStructForEditOrReply(Bridge, RequestId, RequestingSocket, StructPath);
        if (!S)
        {
            return true;
        }

        FGuid G;
        if (!ResolveMemberOrReply(Bridge, RequestId, RequestingSocket, S, Payload, G))
        {
            return true;
        }

        const TArray<FStructVariableDescription>& Vars = FStructureEditorUtils::GetVarDesc(S);
        FStructureEditorUtils::EMovePosition MovePos;
        FGuid TargetGuid;

        if (Position == TEXT("first"))
        {
            if (Vars.Num() == 0) { Bridge.SendAutomationError(RequestingSocket, RequestId, TEXT("Struct has no members to reorder"), TEXT("INVALID_OPERATION")); return true; }
            TargetGuid = Vars[0].VarGuid;
            MovePos = FStructureEditorUtils::EMovePosition::PositionAbove;
        }
        else if (Position == TEXT("last"))
        {
            if (Vars.Num() == 0) { Bridge.SendAutomationError(RequestingSocket, RequestId, TEXT("Struct has no members to reorder"), TEXT("INVALID_OPERATION")); return true; }
            TargetGuid = Vars.Last().VarGuid;
            MovePos = FStructureEditorUtils::EMovePosition::PositionBelow;
        }
        else
        {
            if (RelativeToStr.IsEmpty()) { Bridge.SendAutomationError(RequestingSocket, RequestId, TEXT("Missing required parameter: relativeTo (required for before/after)"), TEXT("MISSING_PARAMETER")); return true; }
            // Pass value as both GUID and NAME: ResolveMemberGuid tries GUID first, then FriendlyName.
            const FGuid RelGuid = ResolveMemberGuid(S, RelativeToStr, RelativeToStr);
            if (!RelGuid.IsValid() || !FStructureEditorUtils::GetVarDescByGuid(S, RelGuid)) { Bridge.SendAutomationError(RequestingSocket, RequestId, TEXT("Relative target member not found"), TEXT("MEMBER_NOT_FOUND")); return true; }
            if (RelGuid == G) { Bridge.SendAutomationError(RequestingSocket, RequestId, TEXT("Cannot move a member relative to itself"), TEXT("INVALID_OPERATION")); return true; }
            TargetGuid = RelGuid;
            MovePos = (Position == TEXT("after")) ? FStructureEditorUtils::EMovePosition::PositionBelow : FStructureEditorUtils::EMovePosition::PositionAbove;
        }

        if (TargetGuid == G)
        {
            // No-op: the member is already at the requested anchor (single-member
            // struct, or already first/last). Report success without moving.
            TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
            Result->SetStringField(TEXT("varGuid"), G.ToString());
            Result->SetStringField(TEXT("position"), Position.IsEmpty() ? TEXT("none") : Position);
            McpHandlerUtils::AddVerification(Result, S);
            Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                TEXT("Struct member reordered"), Result);
            return true;
        }

        FStructureEditorUtils::MoveVariable(S, G, TargetGuid, MovePos);
        FinishStructEdit(S, bSave);

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("varGuid"), G.ToString());
        Result->SetStringField(TEXT("position"), Position);
        McpHandlerUtils::AddVerification(Result, S);
        Bridge.SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Struct member reordered"), Result);
        return true;
    }

    if (Lower == TEXT("set_struct_member_default"))
    {
        FString StructPath = GetJsonStringField(Payload, TEXT("structPath"));
        bool bSave = GetJsonBoolField(Payload, TEXT("save"), true);
        const TSharedPtr<FJsonValue>* DefaultVal = Payload->Values.Find(TEXT("defaultValue"));

        if (StructPath.IsEmpty() || !DefaultVal) { Bridge.SendAutomationError(RequestingSocket, RequestId, TEXT("Missing required parameter: structPath or defaultValue"), TEXT("MISSING_PARAMETER")); return true; }

        UUserDefinedStruct* S = LoadStructForEditOrReply(Bridge, RequestId, RequestingSocket, StructPath);
        if (!S) { return true; }

        FGuid G;
        if (!ResolveMemberOrReply(Bridge, RequestId, RequestingSocket, S, Payload, G)) { return true; }

        FStructureEditorUtils::CompileStructure(S);
        FProperty* Prop = FStructureEditorUtils::GetPropertyByGuid(S, G);
        if (!Prop) { Bridge.SendAutomationError(RequestingSocket, RequestId, TEXT("Struct member property not found"), TEXT("MEMBER_NOT_FOUND")); return true; }

        const FString ExportText = BuildDefaultExportText(S, Prop, *DefaultVal);

        // A non-empty defaultValue that cannot be converted yields an empty
        // export text. Applying it would silently clear the existing default.
        // Reject invalid input instead of clearing; only treat empty export text
        // as a valid clear when the input itself was empty/null.
        const TSharedPtr<FJsonValue>& DefaultValueJson = *DefaultVal;
        const bool bInputIsEmpty =
            !DefaultValueJson.IsValid() ||
            DefaultValueJson->Type == EJson::Null ||
            (DefaultValueJson->Type == EJson::String && DefaultValueJson->AsString().IsEmpty());
        if (ExportText.IsEmpty() && !bInputIsEmpty)
        {
            Bridge.SendAutomationError(RequestingSocket, RequestId,
                TEXT("defaultValue could not be converted to the member property type"), TEXT("INVALID_DEFAULT"));
            return true;
        }

        if (!SetMemberDefault(S, G, ExportText))
        {
            Bridge.SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("The engine takes no such default for %s; nothing was changed."), *Prop->GetCPPType()), TEXT("INVALID_DEFAULT"));
            return true;
        }
        FinishStructEdit(S, bSave);

        const FStructVariableDescription* VarDesc = FStructureEditorUtils::GetVarDescByGuid(S, G);
        const FString VerifiedDefault = VarDesc ? VarDesc->DefaultValue : ExportText;

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("varGuid"), G.ToString());
        Result->SetStringField(TEXT("default"), VerifiedDefault);
        McpHandlerUtils::AddVerification(Result, S);
        Bridge.SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Struct member default value set"), Result);
        return true;
    }

    if (Lower == TEXT("set_struct_member_metadata"))
    {
        FString StructPath = GetJsonStringField(Payload, TEXT("structPath"));
        bool bSave = GetJsonBoolField(Payload, TEXT("save"), true);

        UUserDefinedStruct* S = LoadStructForEditOrReply(Bridge, RequestId, RequestingSocket, StructPath);
        if (!S) { return true; }

        FGuid G;
        if (!ResolveMemberOrReply(Bridge, RequestId, RequestingSocket, S, Payload, G)) { return true; }

        ApplyStructMemberTooltipAndMetadata(S, G, Payload);

        FinishStructEdit(S, bSave);

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("varGuid"), G.ToString());
        McpHandlerUtils::AddVerification(Result, S);
        Bridge.SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Struct member metadata updated"), Result);
        return true;
    }

    return false;
}

