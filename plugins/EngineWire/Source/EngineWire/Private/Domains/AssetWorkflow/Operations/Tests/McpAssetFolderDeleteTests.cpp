// Copyright (c) 2025 EngineWire Contributors

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetFolderDeleteTest, "EngineWire.AssetWorkflow.FolderDelete",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A folder holding an asset something outside still uses stays, and the refusal names who uses what: delete took it whole
// and said afterwards what it had broken. Together with its user it goes.
bool FMcpAssetFolderDeleteTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Root = TEXT("/Game/McpFolderDelete_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const auto Make = [](const FString& Path)
    {
        UMaterialInstanceConstant* Asset = NewObject<UMaterialInstanceConstant>(CreatePackage(*Path), *FPackageName::GetShortName(Path), RF_Public | RF_Standalone);
        FAssetRegistryModule::AssetCreated(Asset);
        return Asset;
    };
    const FString Kit = Root / TEXT("Kit");
    const FString User = Root / TEXT("MI_User");
    Make(User)->Parent = Make(Kit / TEXT("MI_Base"));
    const auto Delete = [](const TArray<FString>& Paths)
    {
        const FString Id = TEXT("asset-folder-delete-test");
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("action"), TEXT("delete"));
        Payload->SetArrayField(TEXT("paths"), McpHandlerUtils::ToJsonStringArray(Paths));
        return McpCaptureResponse(Id, [&]
        {
            GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr);
        }, false);
    };
    const auto Holds = [](const FString& Folder)
    {
        TArray<FAssetData> Assets;
        FAssetRegistryModule::GetRegistry().GetAssetsByPath(FName(*Folder), Assets, /*bRecursive=*/true);
        return Assets.Num();
    };

    const FMcpCapturedResponse Kept = Delete({Kit});
    TestEqual(TEXT("a folder whose asset something outside uses is kept"), Kept.ErrorCode, FString(TEXT("ASSET_REFERENCED")));
    TestTrue(FString::Printf(TEXT("the refusal names who uses what (%s)"), *Kept.Message),
             Kept.Message.Contains(FString::Printf(TEXT("%s (referenced by %s, which uses MI_Base)"), *Kit, *User)));
    TestEqual(TEXT("nothing of it is gone"), Holds(Kit), 1);

    const FMcpCapturedResponse Gone = Delete({Kit, User});
    TestTrue(FString::Printf(TEXT("deleted with its user it goes (%s)"), *Gone.Message), Gone.bSuccess);
    TestEqual(TEXT("and so does the user"), Holds(Root), 0);
    return true;
}
#endif
