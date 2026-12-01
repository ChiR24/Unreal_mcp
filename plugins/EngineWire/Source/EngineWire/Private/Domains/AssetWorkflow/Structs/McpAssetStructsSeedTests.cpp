// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Structs/McpAssetStructsShared.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EdGraphSchema_K2.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetStructsSeedTest, "EngineWire.AssetWorkflow.Structs.Seed",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool HasMember(UUserDefinedStruct* S, const FGuid& Guid)
{
    return FStructureEditorUtils::GetVarDescByGuid(S, Guid) != nullptr;
}

FGuid AddFloat(UUserDefinedStruct* S)
{
    FEdGraphPinType Pin;
    Pin.PinCategory = UEdGraphSchema_K2::PC_Real;
    Pin.PinSubCategory = UEdGraphSchema_K2::PC_Float;
    FStructureEditorUtils::AddVariable(S, Pin);
    return FStructureEditorUtils::GetVarDesc(S).Last().VarGuid;
}
} // namespace

// Known answers: the placeholder of a struct made here goes when a real member comes, and only then; the same Boolean
// in a struct made elsewhere (no record of it) stays, and so does a placeholder someone has since given a default.
bool FMcpAssetStructsSeedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UPackage* Package = CreatePackage(TEXT("/Temp/McpStructSeedProbe"));

    UUserDefinedStruct* Made = CreateSeededUserStruct(Package, TEXT("S_McpSeedMade"));
    const FGuid Seed = SeededMember(Made);
    TestTrue(TEXT("the engine's placeholder is recorded"), Seed.IsValid() && FStructureEditorUtils::GetVarDesc(Made).Num() == 1);
    TestFalse(TEXT("it stays while it is the only member"), DropSeededMember(Made));
    const FGuid Real = AddFloat(Made);
    TestTrue(TEXT("a real member replaces it"), DropSeededMember(Made) && !HasMember(Made, Seed) && HasMember(Made, Real));
    TestFalse(TEXT("and it is forgotten"), SeededMember(Made).IsValid());

    UUserDefinedStruct* Elsewhere = FStructureEditorUtils::CreateUserDefinedStruct(Package, TEXT("S_McpSeedElsewhere"), RF_Public | RF_Transactional);
    const FGuid Theirs = FStructureEditorUtils::GetVarDesc(Elsewhere)[0].VarGuid;
    AddFloat(Elsewhere);
    TestFalse(TEXT("a struct made elsewhere keeps its Boolean"), DropSeededMember(Elsewhere) || !HasMember(Elsewhere, Theirs));

    UUserDefinedStruct* Adopted = CreateSeededUserStruct(Package, TEXT("S_McpSeedAdopted"));
    const FGuid Kept = SeededMember(Adopted);
    FStructureEditorUtils::ChangeVariableDefaultValue(Adopted, Kept, TEXT("true"));
    AddFloat(Adopted);
    TestFalse(TEXT("a placeholder given a default is a member now"), DropSeededMember(Adopted) || !HasMember(Adopted, Kept));
    return true;
}
#endif
