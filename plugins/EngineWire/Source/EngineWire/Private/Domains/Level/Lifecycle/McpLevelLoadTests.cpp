// Copyright (c) 2025 EngineWire Contributors

#include "Safety/McpSafeOperationsMapLoad.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EditorLevelUtils.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Safety/McpSafeOperationsFolderDelete.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpOpenSublevelTest, "EngineWire.Level.OpenSublevel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A level that the open one streams in is opened by itself. It is in memory as long as the other is open, and the load gave up on it.
bool FMcpOpenSublevelTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const auto OpenNow = [] { return GEditor->GetEditorWorldContext().World(); };
    const FString Before = OpenNow()->GetPackage()->GetName();
    const FString Folder = TEXT("/Game/McpSublevel_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
    const FString Whole = Folder / TEXT("L_Whole"), Part = Folder / TEXT("L_Part");
    for (const FString& Level : {Whole, Part})
    {
        UPackage* const Package = McpCreatePackageOrNull(Level);
        if (!TestNotNull(TEXT("a package for a level"), Package))
        {
            return false;
        }
        UWorld* const Made = UWorld::CreateWorld(EWorldType::Inactive, false, *FPackageName::GetShortName(Level), Package);
        Made->SetFlags(RF_Public | RF_Standalone);
        TestTrue(TEXT("a level is saved"), McpSafeOperations::McpSafeAssetSave(Made));
        Made->DestroyWorld(false);
        McpHandlerUtils::UnloadUnused({Package});
    }
    if (TestTrue(TEXT("the whole opens"), McpSafeOperations::McpSafeLoadMap(Whole)))
    {
        UEditorLevelUtils::AddLevelToWorld(OpenNow(), *Part, ULevelStreamingAlwaysLoaded::StaticClass());
        TestEqual(TEXT("with the part in it"), OpenNow()->GetLevels().Num(), 2);
        TestTrue(TEXT("the part opens by itself"), McpSafeOperations::McpSafeLoadMap(Part));
        TestEqual(TEXT("and is the open level"), OpenNow()->GetPackage()->GetName(), Part);
    }
    TestTrue(TEXT("back to the level from before"), Before.StartsWith(TEXT("/Temp/")) ? UEditorLoadingAndSavingUtils::NewBlankMap(false) != nullptr : McpSafeOperations::McpSafeLoadMap(Before));
    McpSafeOperations::McpSafeDeleteFolder(Folder);
    IFileManager::Get().DeleteDirectory(*FPackageName::LongPackageNameToFilename(Folder), false, true);
    return true;
}
#endif
