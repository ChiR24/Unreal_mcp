#include "Domains/AssetWorkflow/Structs/McpAssetStructsShared.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"


bool HandleStructImportActions(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Action, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    const FString Lower = Action.ToLower();

    if (Lower == TEXT("import_struct"))
    {
        FString Name = GetJsonStringField(Payload, TEXT("name"));
        FString Path = GetJsonStringField(Payload, TEXT("path"), TEXT("/Game/Structs"));
        FString StructPath = GetJsonStringField(Payload, TEXT("structPath"));
        bool bSave = GetJsonBoolField(Payload, TEXT("save"), true);

        const TArray<TSharedPtr<FJsonValue>>* MembersArr = nullptr;
        // sourcePath: a JSON file inside the project holding the member list,
        // either a bare array or an object with a members array (the shape
        // export_struct returns). It was declared and never read.
        TArray<TSharedPtr<FJsonValue>> FileMembers;
        const FString SourcePath = GetJsonStringField(Payload, TEXT("sourcePath"));
        if (!Payload->TryGetArrayField(TEXT("members"), MembersArr) && !SourcePath.IsEmpty())
        {
            FString ResolvedPath, PathError, Text;
            if (!McpResolveProjectFilePath(SourcePath, ResolvedPath, PathError))
            {
                Bridge.SendAutomationError(RequestingSocket, RequestId, PathError, TEXT("SECURITY_VIOLATION"));
                return true;
            }
            TSharedPtr<FJsonValue> Parsed;
            const bool bRead = FFileHelper::LoadFileToString(Text, *ResolvedPath);
            const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
            if (!bRead || !FJsonSerializer::Deserialize(Reader, Parsed) || !Parsed.IsValid())
            {
                Bridge.SendAutomationError(RequestingSocket, RequestId,
                    FString::Printf(TEXT("sourcePath '%s' is not a readable JSON file."), *SourcePath), TEXT("INVALID_SOURCE"));
                return true;
            }
            const TSharedPtr<FJsonObject>* FileObj = nullptr;
            const TArray<TSharedPtr<FJsonValue>>* Nested = nullptr;
            if (Parsed->Type == EJson::Array) { FileMembers = Parsed->AsArray(); }
            else if (Parsed->TryGetObject(FileObj) && (*FileObj)->TryGetArrayField(TEXT("members"), Nested) && Nested) { FileMembers = *Nested; }
            MembersArr = &FileMembers;
        }
        if (!MembersArr || MembersArr->Num() == 0)
        {
            Bridge.SendAutomationError(RequestingSocket, RequestId,
                TEXT("Missing required parameter: members (array), or sourcePath naming a JSON file that holds one"), TEXT("MISSING_PARAMETER"));
            return true;
        }

        UUserDefinedStruct* S = nullptr;
        FString FinalName = Name;
        FString PackageName;

        if (!StructPath.IsEmpty())
        {
            S = LoadStructForEditOrReply(Bridge, RequestId, RequestingSocket, StructPath);
            if (!S)
            {
                return true;
            }
            PackageName = S->GetOutermost()->GetName();
            FinalName = S->GetName();
        }
        else
        {
            if (FinalName.IsEmpty())
            {
                Bridge.SendAutomationError(RequestingSocket, RequestId,
                    TEXT("Missing required parameter: name (or structPath)"), TEXT("MISSING_PARAMETER"));
                return true;
            }
            FString PathError;
            FString SanitizedName = SanitizeAssetName(FinalName);
            if (!ValidateAssetCreationPath(Path, SanitizedName, PackageName, PathError))
            {
                Bridge.SendAutomationError(RequestingSocket, RequestId, PathError, TEXT("PACKAGE_CREATE_FAILED"));
                return true;
            }
            FString CreateError, CreateCode;
            UPackage* Package = McpCreatePackageForNewAsset(PackageName, CreateError, CreateCode);
            if (!Package)
            {
                Bridge.SendAutomationError(RequestingSocket, RequestId, CreateError, CreateCode);
                return true;
            }
            S = CreateSeededUserStruct(Package, SanitizedName);
            if (!S)
            {
                Bridge.SendAutomationError(RequestingSocket, RequestId,
                    TEXT("Failed to create user defined struct"), TEXT("ASSET_CREATE_FAILED"));
                return true;
            }
            FinalName = SanitizedName;
        }

        const FString AssetPath = PackageName + TEXT(".") + FinalName;
        const FName SelfPath = StructPath.IsEmpty() ? FName(*AssetPath) : FName(*StructPath);
        const bool bCreatedNew = StructPath.IsEmpty();
        // A struct this call made and never registered goes when the call fails, so the name stays free for the next
        // try: left in its package, it held the path and the next import_struct of that name was ASSET_ALREADY_EXISTS.
        auto DropNewStruct = [S, bCreatedNew]()
        {
            if (bCreatedNew)
            {
                S->ClearFlags(RF_Public | RF_Standalone);
                S->MarkAsGarbage();
            }
        };
        TArray<FParsedMember> ParsedMembers;
        TArray<FString> Failures;
        const bool bValid = ValidateStructMembers(*MembersArr, SelfPath, ParsedMembers, Failures);
        if (!bValid || !CheckStructMembersFit(S, ParsedMembers, false, Failures))
        {
            DropNewStruct();
            TSharedPtr<FJsonObject> ValidationResult = McpHandlerUtils::CreateResultObject();
            ValidationResult->SetStringField(TEXT("assetPath"), AssetPath);
            ValidationResult->SetStringField(TEXT("structName"), FinalName);
            ValidationResult->SetNumberField(TEXT("imported"), 0);
            ValidationResult->SetNumberField(TEXT("failed"), Failures.Num());
            ValidationResult->SetArrayField(TEXT("failures"), McpHandlerUtils::ToJsonStringArray(Failures));
            Bridge.SendAutomationResponse(RequestingSocket, RequestId, false,
                FString::Printf(TEXT("Struct import validation failed: %d member(s) rejected; nothing was changed"), Failures.Num()),
                ValidationResult);
            return true;
        }

        // The members as they were, which a failed import puts back: a cancelled transaction undoes nothing, and the
        // members it removed and added stayed under a "rolled back" reply.
        const TArray<FStructVariableDescription> Snapshot = FStructureEditorUtils::GetVarDesc(S);
        FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "ImportStruct", "Import Struct Members"));

        // The old members step aside under names no import asks for, so the new ones take their names, and go once the
        // new ones hold the struct: the engine never lets a struct go empty, and removing them first kept the last one.
        for (const FStructVariableDescription& Var : Snapshot)
        {
            FStructureEditorUtils::RenameVariable(S, Var.VarGuid, TEXT("McpReplaced_") + Var.VarGuid.ToString());
        }
        TArray<FString> ApplyFailures;
        const int32 Applied = ApplyParsedStructMembers(S, ParsedMembers, ApplyFailures);
        bool bReplaced = Applied == ParsedMembers.Num();
        const FGuid Seed = SeededMember(S);
        for (const FStructVariableDescription& Var : Snapshot)
        {
            bReplaced = bReplaced && (Var.VarGuid == Seed ? DropSeededMember(S) : FStructureEditorUtils::RemoveVariable(S, Var.VarGuid));
        }
        const TArray<FStructVariableDescription>& Now = FStructureEditorUtils::GetVarDesc(S);
        bReplaced = bReplaced && Now.Num() == ParsedMembers.Num();
        for (int32 i = 0; bReplaced && i < Now.Num(); ++i)
        {
            bReplaced = Now[i].FriendlyName.Equals(ParsedMembers[i].Name, ESearchCase::IgnoreCase) && FStructureEditorUtils::GetPropertyByGuid(S, Now[i].VarGuid);
        }

        if (!bReplaced)
        {
            TSharedPtr<FJsonObject> FailureResult = McpHandlerUtils::CreateResultObject();
            FailureResult->SetStringField(TEXT("structName"), FinalName);
            FailureResult->SetNumberField(TEXT("imported"), 0);
            FailureResult->SetNumberField(TEXT("failed"), ParsedMembers.Num() - Applied);
            FailureResult->SetArrayField(TEXT("failures"), McpHandlerUtils::ToJsonStringArray(ApplyFailures));
            const FString What = FString::Printf(TEXT("Struct import failed: %d of %d member(s) could be added"), Applied, ParsedMembers.Num());
            if (bCreatedNew)
            {
                DropNewStruct();
                Bridge.SendAutomationResponse(RequestingSocket, RequestId, false, What + TEXT("; the struct was not created."), FailureResult, TEXT("STRUCT_IMPORT_FAILED"));
                return true;
            }
            // Reached only past CheckStructMembersFit, on a refusal the engine gave no sign of beforehand. The members
            // come back with their guids, names, types and defaults; values other assets stored for them (DataTable rows,
            // Blueprint defaults) were cleared when they were removed and are not brought back.
            FailureResult->SetStringField(TEXT("assetPath"), AssetPath);
            const bool bRestored = RestoreStructMembers(S, Snapshot);
            McpRefreshStructDependents(S);
            FailureResult->SetBoolField(TEXT("restored"), bRestored);
            FailureResult->SetArrayField(TEXT("members"), StructMembersToJson(S));
            if (bRestored)
            {
                FailureResult->SetNumberField(TEXT("restoredMembers"), Snapshot.Num());
            }
            Bridge.SendAutomationResponse(RequestingSocket, RequestId, false,
                What + (bRestored ? FString::Printf(TEXT("; the struct holds its %d earlier member(s) again, and values other assets stored in them may be back at their defaults. It was not saved."), Snapshot.Num())
                                  : FString(TEXT("; the struct could not be put back as it was, and holds the members listed. It was not saved."))),
                FailureResult, bRestored ? TEXT("STRUCT_IMPORT_FAILED") : TEXT("STRUCT_RESTORE_FAILED"));
            return true;
        }

        if (bCreatedNew)
        {
            // Only register creation for genuinely new structs. On the update
            // path the asset is already in the registry and is refreshed when
            // the package is marked dirty / saved (IAssetRegistry has no
            // AssetUpdated in this engine version).
            FAssetRegistryModule::AssetCreated(S);
        }
        FinishStructEdit(S, bSave);

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("assetPath"), AssetPath);
        Result->SetStringField(TEXT("structName"), FinalName);
        Result->SetNumberField(TEXT("imported"), Applied);
        Result->SetNumberField(TEXT("failed"), ApplyFailures.Num());
        Result->SetStringField(TEXT("status"), UserDefinedStructureStatusToString(S->Status));
        McpHandlerUtils::AddVerification(Result, S);
        Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
            TEXT("Struct imported"), Result);
        return true;
    }

    return false;
}

