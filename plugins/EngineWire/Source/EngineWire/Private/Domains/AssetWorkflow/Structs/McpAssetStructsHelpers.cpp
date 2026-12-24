#include "Domains/AssetWorkflow/Structs/McpAssetStructsShared.h"

#include "Foundation/BridgeHelpers/Properties/McpPropApply.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"
#include "UObject/StructOnScope.h"


FGuid ResolveMemberGuid(UUserDefinedStruct* S, const FString& VarGuidStr, const FString& MemberName)
{
    FGuid G;
    if (!VarGuidStr.IsEmpty() && FGuid::Parse(VarGuidStr, G))
    {
        if (FStructureEditorUtils::GetVarDescByGuid(S, G))
        {
            return G;
        }
    }

    if (!MemberName.IsEmpty())
    {
        for (FStructVariableDescription& Var : FStructureEditorUtils::GetVarDesc(S))
        {
            if (Var.FriendlyName == MemberName)
            {
                return Var.VarGuid;
            }
        }
    }

    return FGuid();
}

bool ResolveMemberOrReply(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
    UUserDefinedStruct* S, const TSharedPtr<FJsonObject>& Payload, FGuid& OutGuid)
{
    OutGuid = ResolveMemberGuid(S, GetJsonStringField(Payload, TEXT("varGuid")), GetJsonStringField(Payload, TEXT("memberName")));
    if (!OutGuid.IsValid())
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("Struct member not found"), TEXT("MEMBER_NOT_FOUND"));
    }
    return OutGuid.IsValid();
}

bool FinishStructEdit(UUserDefinedStruct* S, bool bSave)
{
    McpRefreshStructDependents(S);
    S->GetOutermost()->MarkPackageDirty();
    return bSave && McpSafeOperations::McpSafeAssetSave(S);
}

bool ValidateStructMembers(
    const TArray<TSharedPtr<FJsonValue>>& Members,
    const FName& SelfStructPath,
    TArray<FParsedMember>& OutParsed,
    TArray<FString>& OutFailures)
{
    OutParsed.Reset();
    OutFailures.Reset();
    OutParsed.Reserve(Members.Num());

    for (const TSharedPtr<FJsonValue>& MemberVal : Members)
    {
        const TSharedPtr<FJsonObject>* MemberObj = nullptr;
        if (!MemberVal->TryGetObject(MemberObj) || !MemberObj || !(*MemberObj).IsValid())
        {
            OutFailures.Add(TEXT("member entry is not a JSON object"));
            continue;
        }
        // Accept both field-name conventions for parity:
        //   - short form: "name" / "type" (used by import_struct payloads)
        //   - long form:  "memberName" / "memberType" (matches add_struct_member schema)
        FString MemberName, MemberType;
        const bool bHasShort = (*MemberObj)->TryGetStringField(TEXT("name"), MemberName) &&
                               (*MemberObj)->TryGetStringField(TEXT("type"), MemberType);
        if (!bHasShort)
        {
            const bool bHasLong = (*MemberObj)->TryGetStringField(TEXT("memberName"), MemberName) &&
                                  (*MemberObj)->TryGetStringField(TEXT("memberType"), MemberType);
            if (!bHasLong)
            {
                OutFailures.Add(TEXT("member missing required 'name'/'type' or 'memberName'/'memberType' field"));
                continue;
            }
        }
        if (MemberName.IsEmpty() || MemberType.IsEmpty())
        {
            OutFailures.Add(FString::Printf(TEXT("member has empty name or type (name=%s)"), *MemberName));
            continue;
        }

        const McpBlueprintUtils::FTypeResolutionResult Resolved =
            McpBlueprintUtils::ResolvePinType(MemberType, SelfStructPath);
        if (!Resolved.bSuccess)
        {
            OutFailures.Add(FString::Printf(TEXT("member '%s' type '%s' rejected: %s"),
                *MemberName, *MemberType, *Resolved.OutError));
            continue;
        }

        FParsedMember V;
        V.Name = MemberName;
        V.PinType = Resolved.PinType;
        V.TypeStr = MemberType;
        FString DefaultStr;
        if ((*MemberObj)->TryGetStringField(TEXT("defaultValue"), DefaultStr) && !DefaultStr.IsEmpty())
        {
            V.Default = DefaultStr;
        }
        else if ((*MemberObj)->TryGetStringField(TEXT("default"), DefaultStr))
        {
            V.Default = DefaultStr;
        }
        (*MemberObj)->TryGetStringField(TEXT("tooltip"), V.Tooltip);
        const TSharedPtr<FJsonObject>* Meta = nullptr;
        // export_struct writes the key as metaData; add_struct_member takes metadata.
        if (((*MemberObj)->TryGetObjectField(TEXT("metadata"), Meta) || (*MemberObj)->TryGetObjectField(TEXT("metaData"), Meta)) && Meta && (*Meta).IsValid())
        {
            V.Metadata = *Meta;
        }
        OutParsed.Add(MoveTemp(V));
    }

    return OutFailures.Num() == 0;
}

bool SetMemberDefault(UUserDefinedStruct* S, const FGuid& Guid, const FString& Text)
{
    if (FStructureEditorUtils::ChangeVariableDefaultValue(S, Guid, Text))
    {
        return true;
    }
    const FStructVariableDescription* const Member = FStructureEditorUtils::GetVarDescByGuid(S, Guid);
    return Member && Member->DefaultValue == Text; // the engine answers false as well for the default the member has already
}

int32 ApplyParsedStructMembers(
    UUserDefinedStruct* S,
    const TArray<FParsedMember>& Parsed,
    TArray<FString>& OutFailures)
{
    OutFailures.Reset();
    int32 Applied = 0;
    if (!S)
    {
        OutFailures.Add(TEXT("ApplyParsedStructMembers: null struct"));
        return 0;
    }
    for (const FParsedMember& V : Parsed)
    {
        if (!FStructureEditorUtils::AddVariable(S, V.PinType))
        {
            OutFailures.Add(FString::Printf(
                TEXT("member '%s' could not be added (invalid or unsupported type '%s')"),
                *V.Name, *V.TypeStr));
            continue;
        }
        const FGuid G = FStructureEditorUtils::GetVarDesc(S).Last().VarGuid;
        // The engine keeps member names unique: a name another member holds was not taken, and the member kept a name
        // of the engine's making, under which it was counted as added.
        if (!FStructureEditorUtils::GetVarDesc(S).Last().FriendlyName.Equals(V.Name, ESearchCase::IgnoreCase) &&
            !FStructureEditorUtils::RenameVariable(S, G, V.Name))
        {
            FStructureEditorUtils::RemoveVariable(S, G);
            OutFailures.Add(FString::Printf(TEXT("member '%s' was not added: another member of the struct has that name"), *V.Name));
            continue;
        }

        if (FStructureEditorUtils::GetVarDescByGuid(S, G))
        {
            if (!V.Default.IsEmpty() && !SetMemberDefault(S, G, V.Default))
            {
                FStructureEditorUtils::RemoveVariable(S, G);
                OutFailures.Add(FString::Printf(TEXT("member '%s' was not added: '%s' is no default for %s"), *V.Name, *V.Default, *V.TypeStr));
                continue;
            }
            if (!V.Tooltip.IsEmpty())
            {
                FStructureEditorUtils::ChangeVariableTooltip(S, G, V.Tooltip);
            }
#if MCP_HAS_STRUCT_VARIABLE_METADATA
            if (V.Metadata.IsValid())
            {
                for (const auto& Pair : V.Metadata->Values)
                {
                    FStructureEditorUtils::SetMetaData(S, G, *Pair.Key, Pair.Value->AsString());
                }
            }
#endif
        }
        ++Applied;
    }
    return Applied;
}

TSharedPtr<FJsonObject> VariableDescriptionToJson(const FStructVariableDescription& Var)
{
    TSharedPtr<FJsonObject> Member = MakeShared<FJsonObject>();
    Member->SetStringField(TEXT("guid"), Var.VarGuid.ToString());
    Member->SetStringField(TEXT("name"), Var.FriendlyName);
    Member->SetStringField(TEXT("type"), PinTypeToSummary(Var.ToPinType()));
    Member->SetStringField(TEXT("default"), Var.DefaultValue);
    Member->SetStringField(TEXT("tooltip"), Var.ToolTip);
    Member->SetStringField(TEXT("containerType"),
        McpEnumName(Var.ContainerType));

    TSharedPtr<FJsonObject> MetaObj = MakeShared<FJsonObject>();
#if MCP_HAS_STRUCT_VARIABLE_METADATA
    for (const TPair<FName, FString>& Meta : Var.MetaData)
    {
        MetaObj->SetStringField(Meta.Key.ToString(), Meta.Value);
    }
#endif
    Member->SetObjectField(TEXT("metaData"), MetaObj);

    return Member;
}

FString UserDefinedStructureStatusToString(EUserDefinedStructureStatus Status)
{
    // "UDSS_UpToDate" -> "UpToDate".
    return McpEnumName(Status).RightChop(5);
}

FString BuildDefaultExportText(UUserDefinedStruct* S, FProperty* Prop, const TSharedPtr<FJsonValue>& JsonValue)
{
    // Converted in a scratch copy of the struct, never in its own default instance, and read back at the
    // member's offset: reading the struct's first bytes set a Float after a String to 0 under a success reply.
    FStructOnScope Scratch(S);
    void* Container = Scratch.GetStructMemory();

    FString ApplyError;
    if (::ApplyJsonValueToProperty(Container, Prop, JsonValue, ApplyError))
    {
        FString OutStr;
        const void* Value = Prop->ContainerPtrToValuePtr<void>(Container);
        MCP_PROPERTY_EXPORT_TEXT(Prop, OutStr, Value, Value, nullptr, PPF_None);
        return OutStr;
    }

    UE_LOG(LogEngineWireSubsystem, Warning, TEXT("McpStructHandlers: failed to apply default value: %s"), *ApplyError);
    return TEXT("");
}

void ForEachReferencingAsset(UUserDefinedStruct* S, TFunction<void(UObject*)> Callback)
{
    if (!S || !Callback) return;

    IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();

    TArray<FAssetIdentifier> Refs;
    AR.GetReferencers(
        FAssetIdentifier(S->GetOutermost()->GetFName()),
        Refs);

    for (const FAssetIdentifier& Ref : Refs)
    {
        // Referencers are recorded at the package level (e.g. "/Game/DataTables/DTdep"),
        // but the asset object path needs the asset name (e.g. "/Game/DataTables/DTdep.DTdep").
        // Resolving the package to its contained asset(s) keeps search_struct_usage correct.
        TArray<FAssetData> PackageAssets;
        AR.GetAssetsByPackageName(Ref.PackageName, PackageAssets);
        for (const FAssetData& AssetData : PackageAssets)
        {
            if (AssetData.IsValid())
            {
                if (UObject* Asset = AssetData.GetAsset())
                {
                    Callback(Asset);
                }
            }
        }
    }
}

void ForEachReferencingBlueprint(UUserDefinedStruct* S, TFunction<void(UBlueprint*)> Callback)
{
    ForEachReferencingAsset(S, [Callback](UObject* Asset)
    {
        if (UBlueprint* BP = Cast<UBlueprint>(Asset))
        {
            Callback(BP);
        }
    });
}


