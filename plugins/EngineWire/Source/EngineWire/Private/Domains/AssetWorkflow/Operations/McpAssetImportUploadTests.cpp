// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Operations/McpAssetImportUpload.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportUploadTest, "EngineWire.AssetWorkflow.ImportUpload",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
TSharedPtr<FJsonObject> Sent(const FString& Data, const FString& Name)
{
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("sourceData"), Data);
    Payload->SetStringField(TEXT("fileName"), Name);
    return Payload;
}

int32 StagedFolders()
{
    TArray<FString> Folders;
    IFileManager::Get().FindFiles(Folders, *FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("Imports"), TEXT("*")), false, true);
    return Folders.Num();
}
} // namespace

// A sent file's folder goes with the last reference to it unless the import kept it (it made an asset, whose source for
// reimport the file is), and a refused file leaves none.
bool FMcpImportUploadTest::RunTest(const FString& Parameters)
{
    const FString Triangle = FBase64::Encode(FString(TEXT("v 0 0 0\nv 100 0 0\nv 0 100 0\nf 1 2 3\n")));
    const int32 Before = StagedFolders();
    FString Path, Why, Code;
    {
        const TSharedPtr<McpImportUpload::FStaged> Staged = McpImportUpload::Write(Sent(Triangle, TEXT("Tri.obj")), Path, Why, Code);
        TestTrue(TEXT("a sent file is written"), Staged.IsValid() && FPaths::FileExists(Path));
        TestEqual(TEXT("in a folder of its own"), StagedFolders(), Before + 1);
    }
    TestFalse(TEXT("an import that made nothing leaves no file"), FPaths::FileExists(Path));
    TestEqual(TEXT("nor its folder"), StagedFolders(), Before);

    FString KeptFolder;
    {
        const TSharedPtr<McpImportUpload::FStaged> Staged = McpImportUpload::Write(Sent(Triangle, TEXT("Tri.obj")), Path, Why, Code);
        if (!TestTrue(TEXT("written again"), Staged.IsValid()))
        {
            return false;
        }
        Staged->Keep();
        KeptFolder = Staged->GetFolder();
    }
    TestTrue(TEXT("a kept file stays as the asset's source"), FPaths::FileExists(Path));
    IFileManager::Get().DeleteDirectory(*KeptFolder, false, true);

    TestFalse(TEXT("data that is not base64 is refused"), McpImportUpload::Write(Sent(TEXT("%%% not base64 %%%"), TEXT("Tri.obj")), Path, Why, Code).IsValid());
    TestEqual(TEXT("as INVALID_ARGUMENT"), Code, FString(TEXT("INVALID_ARGUMENT")));
    TestFalse(TEXT("a file name with a folder is refused"), McpImportUpload::Write(Sent(Triangle, TEXT("../Tri.obj")), Path, Why, Code).IsValid());
    // One base64 quad over the schema's maxLength (4,194,304 characters): what a door that checks no schema still refuses.
    TestFalse(TEXT("more than MaxBytes is refused"), McpImportUpload::Write(Sent(FString::ChrN(4194308, TEXT('A')), TEXT("Big.obj")), Path, Why, Code).IsValid());
    TestEqual(TEXT("as OUT_OF_RANGE, as the schema refuses it"), Code, FString(TEXT("OUT_OF_RANGE")));
    TestEqual(TEXT("and no refusal leaves a folder"), StagedFolders(), Before);
    return true;
}
#endif
