#include "Domains/AssetWorkflow/Structs/McpAssetStructsShared.h"

#include "Foundation/Blueprint/McpBlueprintUtils.h"


bool AddStructMembersFromArray(
    UEngineWireSubsystem& Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    const TArray<TSharedPtr<FJsonValue>>* MembersArr = nullptr;
    if (!Payload.IsValid() || !Payload->TryGetArrayField(TEXT("members"), MembersArr) ||
        !MembersArr || MembersArr->Num() == 0)
    {
        return false;
    }
    const FString StructPath = GetJsonStringField(Payload, TEXT("structPath"));
    UUserDefinedStruct* S = StructPath.IsEmpty()
        ? nullptr
        : LoadObject<UUserDefinedStruct>(nullptr, *StructPath);
    if (!S)
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("Struct not found: %s"), *StructPath), TEXT("ASSET_NOT_FOUND"));
        return true;
    }
    if (RefuseStructEditReachingOutside(Bridge, RequestId, RequestingSocket, S))
    {
        return true;
    }

    TArray<FParsedMember> Parsed;
    TArray<FString> Failures;
    // Refuse the whole batch on a bad entry rather than half-building a struct:
    // a partially applied member list is worse than none, because the caller
    // cannot tell which half landed.
    if (!ValidateStructMembers(*MembersArr, FName(*StructPath), Parsed, Failures) || !CheckStructMembersFit(S, Parsed, true, Failures))
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("No member was added; %d of %d entries are invalid: %s"),
                Failures.Num(), MembersArr->Num(), *FString::Join(Failures, TEXT("; "))),
            TEXT("TYPE_RESOLUTION_FAILED"));
        return true;
    }

    // Reached only on a refusal CheckStructMembersFit saw no sign of: the members added before it go again, so the
    // batch stays all or nothing.
    const TArray<FStructVariableDescription> Snapshot = FStructureEditorUtils::GetVarDesc(S);
    const int32 Applied = ApplyParsedStructMembers(S, Parsed, Failures);
    if (Applied < Parsed.Num())
    {
        const bool bRestored = RestoreStructMembers(S, Snapshot);
        Bridge.SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("%s; %d of %d entries could not be added: %s"),
                bRestored ? TEXT("No member was added") : TEXT("The struct could not be put back as it was and was not saved"),
                Parsed.Num() - Applied, Parsed.Num(), *FString::Join(Failures, TEXT("; "))),
            bRestored ? TEXT("MEMBER_NOT_ADDED") : TEXT("STRUCT_RESTORE_FAILED"));
        return true;
    }
    // The placeholder create_struct left goes once real members hold the struct, as for one member added.
    const bool bPlaceholderReplaced = DropSeededMember(S);
    const bool bSave = GetJsonBoolField(Payload, TEXT("save"), true);
    const bool bSaved = FinishStructEdit(S, bSave);

    TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
    Data->SetStringField(TEXT("structPath"), StructPath);
    Data->SetNumberField(TEXT("addedCount"), Applied);
    Data->SetBoolField(TEXT("saved"), bSaved);
    if (bPlaceholderReplaced)
    {
        Data->SetBoolField(TEXT("placeholderReplaced"), true);
    }
    if (!bSave && Applied > 0)
    {
        // A UserDefinedStruct left dirty is a silent time bomb: the members are
        // live for the rest of the session -- readable, connectable, writable from
        // a DataTable -- and then an editor restart reverts the struct and every
        // value stored in those columns is gone. save_all does not rescue it
        // either, because nothing marks the package dirty for that path.
        Data->SetStringField(
            TEXT("persistenceWarning"),
            TEXT("These members exist in memory only. They will survive this session "
                 "but revert on the next editor restart, silently discarding any "
                 "DataTable values written to them. Pass save:true to persist."));
    }
    TArray<TSharedPtr<FJsonValue>> Names;
    for (const FParsedMember& M : Parsed)
    {
        Names.Add(MakeShared<FJsonValueString>(M.Name));
    }
    Data->SetArrayField(TEXT("memberNames"), Names);
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
        FString::Printf(TEXT("Added %d struct member(s)"), Applied), Data);
    return true;
}

