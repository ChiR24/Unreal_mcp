// The checks and the restore that keep a struct edit all or nothing: what the engine would refuse is found before
// anything changes, and an edit the engine still refuses part way is put back from a snapshot of the members.

#include "Domains/AssetWorkflow/Structs/McpAssetStructsShared.h"

bool CheckStructMembersFit(UUserDefinedStruct* S, const TArray<FParsedMember>& Parsed, bool bBesideExisting, TArray<FString>& OutFailures)
{
    TSet<FString> Names; // FString hashes and compares without case, as the engine's member names do
    for (const FParsedMember& V : Parsed)
    {
        FString Why;
        bool bTwice = false;
        Names.Add(V.Name, &bTwice);
        if (!FStructureEditorUtils::CanHaveAMemberVariableOfType(S, V.PinType, &Why))
        {
            OutFailures.Add(FString::Printf(TEXT("member '%s' cannot be of type '%s': %s"), *V.Name, *V.TypeStr, *Why));
        }
        else if (bTwice)
        {
            OutFailures.Add(FString::Printf(TEXT("member name '%s' is given more than once"), *V.Name));
        }
        else if (bBesideExisting && !FStructureEditorUtils::IsUniqueVariableFriendlyName(S, V.Name))
        {
            OutFailures.Add(FString::Printf(TEXT("the struct already has a member named '%s'"), *V.Name));
        }
    }
    return OutFailures.Num() == 0;
}

bool StructHoldsMembers(UUserDefinedStruct* S, const TArray<FStructVariableDescription>& Expected)
{
    const TArray<FStructVariableDescription>& Now = FStructureEditorUtils::GetVarDesc(S);
    if (S->Status == EUserDefinedStructureStatus::UDSS_Error || Now.Num() != Expected.Num())
    {
        return false;
    }
    for (int32 i = 0; i < Now.Num(); ++i)
    {
        const FStructVariableDescription& A = Now[i];
        const FStructVariableDescription& B = Expected[i];
        if (A.VarGuid != B.VarGuid || A.VarName != B.VarName || !A.FriendlyName.Equals(B.FriendlyName, ESearchCase::CaseSensitive) ||
            !(A.ToPinType() == B.ToPinType()) || A.DefaultValue != B.DefaultValue || !FStructureEditorUtils::GetPropertyByGuid(S, A.VarGuid))
        {
            return false;
        }
    }
    return true;
}

bool RestoreStructMembers(UUserDefinedStruct* S, const TArray<FStructVariableDescription>& Snapshot)
{
    FStructureEditorUtils::ModifyStructData(S);
    FStructureEditorUtils::GetVarDesc(S) = Snapshot;
    FStructureEditorUtils::OnStructureChanged(S);
    return StructHoldsMembers(S, Snapshot);
}

TArray<TSharedPtr<FJsonValue>> StructMembersToJson(UUserDefinedStruct* S)
{
    TArray<TSharedPtr<FJsonValue>> Members;
    for (const FStructVariableDescription& Var : FStructureEditorUtils::GetVarDesc(S))
    {
        Members.Add(MakeShared<FJsonValueObject>(VariableDescriptionToJson(Var)));
    }
    return Members;
}
