// McpInspectSkeletalNaniteTests.cpp — whether a skeletal mesh is Nanite is read from its own switch.

#include "Domains/Inspect/McpInspectShared.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpInspectSkeletalNaniteTest, "EngineWire.Inspect.SkeletalNanite",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpInspectSkeletalNaniteTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
    if (!TestNotNull(TEXT("the engine's skeletal cube"), Mesh))
    {
        return false;
    }
    const auto Said = [Mesh]
    {
        const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
        McpInspectHandlers::McpDescribeAssetDetails(Mesh, Read);
        return Read->GetBoolField(TEXT("naniteEnabled"));
    };
    const FStructProperty* Settings = FindFProperty<FStructProperty>(USkeletalMesh::StaticClass(), TEXT("NaniteSettings"));
    const FBoolProperty* Switch = Settings ? FindFProperty<FBoolProperty>(Settings->Struct, TEXT("bEnabled")) : nullptr;
    if (!Switch)
    {
        TestFalse(TEXT("an engine without skinned Nanite has none"), Said());
        return true;
    }
    void* const At = Settings->ContainerPtrToValuePtr<void>(Mesh);
    const bool bWas = Switch->GetPropertyValue_InContainer(At);
    for (const bool bOn : {true, false})
    {
        Switch->SetPropertyValue_InContainer(At, bOn);
        TestEqual(TEXT("as it is switched"), Said(), bOn);
    }
    Switch->SetPropertyValue_InContainer(At, bWas);
    return true;
}
#endif
