// Copyright (c) 2025 EngineWire Contributors

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Testing/McpIsolatedTest.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetFolderDeleteTest, "EngineWire.AssetWorkflow.FolderDelete",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A folder holding an asset something outside still uses stays, and the refusal names who uses what: delete took it whole
// and said afterwards what it had broken. Together with its user it goes.
bool FMcpAssetFolderDeleteTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const FString Root = TEXT("/Game/McpFolderDelete_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    TArray<TWeakObjectPtr<UMaterialInstanceConstant>> Made;
    ON_SCOPE_EXIT {
        for (const auto& Held : Made) if (auto* Asset = Held.Get()) {
            if (Asset->IsAsset()) FAssetRegistryModule::AssetDeleted(Asset);
            Asset->GetOutermost()->SetDirtyFlag(false);
            Asset->ClearFlags(RF_Public | RF_Standalone);
            Asset->MarkAsGarbage();
        }
        IFileManager::Get().DeleteDirectory(*FPackageName::LongPackageNameToFilename(Root), false, true);
    };
    const auto Make = [&Made](const FString& Path)
    {
        UMaterialInstanceConstant* Asset = NewObject<UMaterialInstanceConstant>(CreatePackage(*Path), *FPackageName::GetShortName(Path), RF_Public | RF_Standalone);
        FAssetRegistryModule::AssetCreated(Asset);
        Made.Add(Asset);
        return Asset;
    };
    const FString Kit = Root / TEXT("Kit");
    const FString User = Root / TEXT("MI_User");
    UMaterialInstanceConstant* Base = Make(Kit / TEXT("MI_Base"));
    Make(User)->Parent = Base;
    Make(Kit / TEXT("MI_Inner"))->Parent = Base;
    // An actor kept in a file of its own beside a level goes with that level, and is named as it: each one of a level in the
    // folder read as a user from outside, and the folder was never deleted.
    const auto UserOf = [](const TCHAR* ActorFile) { return McpReferencerOutside(ActorFile, TEXT("/Game/Kit/M_Base"), {TEXT("/Game/Kit")}); };
    TestEqual(TEXT("an actor of a level in the folder is no user from outside"), UserOf(TEXT("/Game/__ExternalActors__/Kit/L_Arena/0/AB/CDEF0123")), FString());
    TestEqual(TEXT("one of a level elsewhere is, as that level"), UserOf(TEXT("/Game/__ExternalActors__/Maps/L_City/0/AB/CDEF0123")), FString(TEXT("/Game/Maps/L_City")));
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
    TestEqual(TEXT("nothing of it is gone"), Holds(Kit), 2);

    // With a slash at its end the folder's own assets read as users of each other from outside it.
    // A folder which cannot be removed still holds its references. Try both argument orders.
    const FString UserFolder = Root / TEXT("Owner");
    const FString Protected = Root / TEXT("MI_Protected");
    UMaterialInstanceConstant* ProtectedBase = Make(Protected);
    UMaterialInstanceConstant* Ref = Make(UserFolder / TEXT("MI_Ref"));
    Ref->Parent = ProtectedBase;
    const FString SourceFile = FPackageName::LongPackageNameToFilename(UserFolder) / TEXT("Source.txt");
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(SourceFile), true);
    if (!TestTrue(TEXT("unregistered file fixture"), FFileHelper::SaveStringToFile(TEXT("keep"), *SourceFile))) return false;
    for (const bool bReverse : {false, true}) {
        const auto Reply = Delete(bReverse ? TArray<FString>{UserFolder, Protected} : TArray<FString>{Protected, UserFolder});
        TestFalse(TEXT("undeletable referrer prevents dependent delete"), Reply.bSuccess);
        TestTrue(TEXT("file, asset and reference survive"), IFileManager::Get().FileExists(*SourceFile) && IsValid(Ref) && IsValid(ProtectedBase) && Ref->Parent == ProtectedBase);
    }
    IFileManager::Get().Delete(*SourceFile);
    TestTrue(TEXT("delete the fixture with user first"), Delete({UserFolder, Protected}).bSuccess);
    const FMcpCapturedResponse Gone = Delete({Kit + TEXT("/"), User});
    TestTrue(FString::Printf(TEXT("deleted with its user it goes (%s)"), *Gone.Message), Gone.bSuccess);
    TestEqual(TEXT("and so does the user"), Holds(Root), 0);
    return true;
}
#endif
