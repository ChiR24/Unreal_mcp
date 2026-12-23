#include "Domains/AssetWorkflow/Structs/McpAssetStructsShared.h"

// Tracked delete of a UserDefinedStruct (delete_struct), on the game thread like every handler.
#include "Core/Security/McpReplyJudge.h"
#include "Domains/AssetWorkflow/Operations/McpAssetBulkSelection.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsAssetDelete.h"

// delete_struct
bool HandleStructAssetAction_Delete(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Action, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    const FString Lower = Action.ToLower();

    if (Lower == TEXT("delete_struct"))
    {
        FString StructPath = GetJsonStringField(Payload, TEXT("structPath"));
        if (StructPath.IsEmpty())
        {
            Bridge.SendAutomationError(RequestingSocket, RequestId,
                TEXT("Missing required parameter: structPath"), TEXT("MISSING_PARAMETER"));
            return true;
        }

        UUserDefinedStruct* S = LoadObject<UUserDefinedStruct>(nullptr, *StructPath);
        if (!S)
        {
            // A destructive call says whether it removed anything: "deleted (or did not exist)" read as done for
            // a mistyped path while the real struct stayed.
            Bridge.SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("No Blueprint Struct at '%s'; nothing was deleted."), *StructPath), TEXT("NOT_FOUND"));
            return true;
        }

        // Deleting a struct other assets use breaks their variables and pins (issue #510), so it is refused
        // unless force says to break them; the users are named the way every other delete names them.
        // A caller held to paths never deletes a struct content outside them uses, force or not: that content is told as
        // one referencer, never named or counted (McpOutsideReferencers).
        const FString Package = S->GetOutermost()->GetName();
        const TArray<FString> Users = McpOutsideReferencers(Package, {Package});
        // Content outside those paths that holds or uses the struct (in memory or on disk) is reached by the delete as
        // by any struct edit, so it is refused before anything changes, naming no user.
        if (RefuseStructEditReachingOutside(Bridge, RequestId, RequestingSocket, S))
        {
            return true;
        }
        if ((!GetJsonBoolField(Payload, TEXT("force"), false) || McpUsedOutsideCaller(Users)) && Users.Num() > 0)
        {
            TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
            Result->SetStringField(TEXT("structPath"), StructPath);
            Result->SetNumberField(TEXT("referencerCount"), Users.Num());
            Result->SetArrayField(TEXT("referencers"), McpHandlerUtils::ToJsonStringArray(Users));
            Result->SetBoolField(TEXT("deleted"), false);
            Bridge.SendAutomationResponse(RequestingSocket, RequestId, false,
                FString::Printf(TEXT("Struct '%s' is used by %d asset(s) (referencers). %s"), *StructPath, Users.Num(),
                    McpUsedOutsideCaller(Users) ? McpUsedOutsideCallerNote : TEXT("Pass force:true to delete it anyway, breaking them.")),
                Result, TEXT("STRUCT_IN_USE"));
            return true;
        }

        // The safe force delete: ObjectTools::DeleteObjects without its dialog deletes nothing while anything
        // references the asset, so force:true never forced and a used struct always failed.
        if (!McpSafeOperations::McpDeleteAssetAndFile(StructPath))
        {
            TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
            Result->SetStringField(TEXT("deletedPath"), StructPath);
            Result->SetBoolField(TEXT("deleted"), false);
            Bridge.SendAutomationResponse(RequestingSocket, RequestId, false,
                TEXT("Struct delete failed: the asset or its file is still there."), Result, TEXT("DELETE_FAILED"));
            return true;
        }

        McpRecompileLoadedBlueprints(Users);

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("deletedPath"), StructPath);
        Result->SetBoolField(TEXT("deleted"), true);
        Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
            TEXT("Struct deleted"), Result);
        return true;
    }

    return false;
}
