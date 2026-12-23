// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Operations/McpAssetFbxImportOptions.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportNormalMapTest, "EngineWire.AssetWorkflow.ImportedNormalMap",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A picture the engine took for a normal map is named in the import's reply; a texture named as one, or a plain one, is not.
bool FMcpImportNormalMapTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const auto Warned = [](const TCHAR* Name, const TextureCompressionSettings Settings)
    {
        UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), Name);
        Texture->CompressionSettings = Settings;
        const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
        McpDescribeImport({Texture}, Texture, Texture, Reply);
        Texture->MarkAsGarbage();
        return Reply->HasField(TEXT("warnings"));
    };
    TestTrue(TEXT("a picture taken for a normal map is named"), Warned(TEXT("T_McpWinterScene"), TC_Normalmap));
    TestFalse(TEXT("a normal map is one"), Warned(TEXT("T_McpRock_N"), TC_Normalmap));
    TestFalse(TEXT("a picture is a picture"), Warned(TEXT("T_McpWinterPicture"), TC_Default));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
