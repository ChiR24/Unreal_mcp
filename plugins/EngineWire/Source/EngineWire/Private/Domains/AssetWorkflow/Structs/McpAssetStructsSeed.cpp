// Copyright (c) 2025 EngineWire Contributors
//
// The member the engine seeds into a new UserDefinedStruct (McpAssetStructsShared.h). It is known by the GUID kept in
// the struct's package metadata when the struct was made here, never by its name or type: a struct made in the editor
// whose Boolean still reads MemberVar_0 is a member Blueprints may break or read, and it is left alone.

#include "Domains/AssetWorkflow/Structs/McpAssetStructsShared.h"

#include "EdGraphSchema_K2.h"
#include "UObject/MetaData.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"

namespace
{
const TCHAR* const SeedKey = TEXT("EngineWire.SeededMember");

// The package metadata as one reference: an FMetaData from 5.6, a UMetaData object before.
#if MCP_HAS_PACKAGE_METADATA_STRUCT
FMetaData& MetaOf(UUserDefinedStruct* S)
{
    return S->GetOutermost()->GetMetaData();
}
#else
UMetaData& MetaOf(UUserDefinedStruct* S)
{
    return *S->GetOutermost()->GetMetaData();
}
#endif

// The seed GUID is kept where a compile keeps it. From 5.3 each compile rebuilds the struct's package metadata from its
// editor data, so it lives there too; before, the package metadata is left as it is.
void RecordSeed(UUserDefinedStruct* S, const FGuid& Guid)
{
    const FString Value = Guid.ToString();
#if MCP_HAS_STRUCT_EDITOR_METADATA
    if (UUserDefinedStructEditorData* Editor = Cast<UUserDefinedStructEditorData>(S->EditorData))
    {
        Editor->MetaData.Add(SeedKey, Value);
    }
#endif
    MetaOf(S).SetValue(S, SeedKey, *Value);
}

void ForgetSeed(UUserDefinedStruct* S)
{
#if MCP_HAS_STRUCT_EDITOR_METADATA
    if (UUserDefinedStructEditorData* Editor = Cast<UUserDefinedStructEditorData>(S->EditorData))
    {
        Editor->MetaData.Remove(SeedKey);
    }
#endif
    MetaOf(S).RemoveValue(S, SeedKey);
}
} // namespace

UUserDefinedStruct* CreateSeededUserStruct(UPackage* Package, const FString& Name)
{
    UUserDefinedStruct* Struct = FStructureEditorUtils::CreateUserDefinedStruct(Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
    const TArray<FStructVariableDescription>* Vars = Struct ? &FStructureEditorUtils::GetVarDesc(Struct) : nullptr;
    if (Vars && Vars->Num() == 1)
    {
        RecordSeed(Struct, (*Vars)[0].VarGuid);
    }
    return Struct;
}

FGuid SeededMember(UUserDefinedStruct* S)
{
    FGuid Guid;
    if (!S || !MetaOf(S).HasValue(S, SeedKey) || !FGuid::Parse(MetaOf(S).GetValue(S, SeedKey), Guid))
    {
        return FGuid();
    }
    // A seed someone has since given a type, a default or a tooltip is theirs now.
    const FStructVariableDescription* Var = FStructureEditorUtils::GetVarDescByGuid(S, Guid);
    const bool bUntouched = Var && Var->Category == UEdGraphSchema_K2::PC_Boolean && Var->ContainerType == EPinContainerType::None &&
                            Var->ToolTip.IsEmpty() && (Var->DefaultValue.IsEmpty() || Var->DefaultValue.Equals(TEXT("false"), ESearchCase::IgnoreCase));
    return bUntouched ? Guid : FGuid();
}

bool DropSeededMember(UUserDefinedStruct* S)
{
    const FGuid Seed = SeededMember(S);
    if (!Seed.IsValid() || FStructureEditorUtils::GetVarDesc(S).Num() < 2 || !FStructureEditorUtils::RemoveVariable(S, Seed))
    {
        return false;
    }
    ForgetSeed(S);
    return true;
}
