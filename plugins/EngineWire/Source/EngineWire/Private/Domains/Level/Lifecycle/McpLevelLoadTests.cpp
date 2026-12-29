// Copyright (c) 2025 EngineWire Contributors

#include "Safety/McpSafeOperationsMapLoad.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Core/Requests/McpInflightLedger.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "EditorLevelUtils.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "HAL/FileManager.h"
#include "LevelEditorViewport.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Safety/McpSafeOperationsFolderDelete.h"
#include "Safety/McpSafeOperationsLevelSave.h"
#include "Testing/McpIsolatedTest.h"
#include "UObject/PackageReload.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpOpenSublevelTest, "EngineWire.Level.OpenSublevel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSaveLevelAsTest, "EngineWire.Level.SaveAs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLevelMeshesTest, "EngineWire.Level.MeshesReadAgain", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
UWorld* LevelNowOpen() { return GEditor->GetEditorWorldContext().World(); }

// An empty level at Path, saved and out of memory again.
bool MakeLevelFile(const FString& Path)
{
    UPackage* const Package = McpCreatePackageOrNull(Path);
    if (!Package)
    {
        return false;
    }
    UWorld* const Made = UWorld::CreateWorld(EWorldType::Inactive, false, *FPackageName::GetShortName(Path), Package);
    Made->SetFlags(RF_Public | RF_Standalone);
    const bool bSaved = McpSafeOperations::McpSafeAssetSave(Made);
    Made->DestroyWorld(false);
    McpHandlerUtils::UnloadUnused({Package});
    return bSaved;
}

// Back to the level from before, and Folder gone.
bool PutBackAndClear(const FString& Before, const FString& Folder)
{
    const bool bBack = Before.StartsWith(TEXT("/Temp/")) ? UEditorLoadingAndSavingUtils::NewBlankMap(false) != nullptr : McpSafeOperations::McpSafeLoadMap(Before);
    McpSafeOperations::McpSafeDeleteFolder(Folder);
    IFileManager::Get().DeleteDirectory(*FPackageName::LongPackageNameToFilename(Folder), false, true);
    return bBack;
}
} // namespace

// Saved as another, a level is left for that one, as by the editor's own Save As: what comes next is done in the new one. It went on in
// the old one, which a session emptied and saved over. A sublevel's unsaved changes would be lost by that: refused, and nothing is saved.
bool FMcpSaveLevelAsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const FString Before = LevelNowOpen()->GetPackage()->GetName();
    const FString Folder = TEXT("/Game/McpSaveAs_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
    const FString First = Folder / TEXT("L_First"), Second = Folder / TEXT("L_Second"), Part = Folder / TEXT("L_Part");
    // The reply waits until the level has settled: captured under the path, and read once it is there.
    const auto SaveAs = [](const FString& Path)
    {
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("action"), TEXT("save_level_as"));
        Payload->SetStringField(TEXT("savePath"), Path);
        UEngineWireSubsystem* const Bridge = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
        const auto Call = [&] { Bridge->RunHandlerInProcess(Path, TEXT("manage_level"), Payload, nullptr); };
        FMcpResponseCaptureRegistry::Get().Begin(Path, false);
        Bridge->IsProcessingAutomationRequest() ? Call() : Bridge->RunLatentReply(Path, TEXT("manage_level save_level_as"), Call);
    };
    const bool bReady = MakeLevelFile(First) && MakeLevelFile(Part) && McpSafeOperations::McpSafeLoadMap(First);
    if (TestTrue(TEXT("two levels, the first of them open"), bReady))
    {
        LevelNowOpen()->SpawnActor<AStaticMeshActor>()->MarkPackageDirty();
        SaveAs(Second);
    }
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Before, Folder, First, Second, Part, SaveAs, bReady, Until = FPlatformTime::Seconds() + 60.0]() -> bool
    {
        FMcpResponseCaptureRegistry& Replies = FMcpResponseCaptureRegistry::Get();
        if (bReady && !Replies.HasReply(Second) && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        const auto Stones = []
        {
            int32 Count = 0;
            for (TActorIterator<AStaticMeshActor> It(LevelNowOpen()); It; ++It) ++Count;
            return Count;
        };
        if (bReady)
        {
            const FMcpCapturedResponse Said = Replies.End(Second);
            TestTrue(TEXT("saved as another: ") + Said.Message, Said.bSuccess && Said.Message.Contains(First) && Said.Result.IsValid() && Said.Result->GetBoolField(TEXT("saved")));
            TestEqual(TEXT("which is the open level"), LevelNowOpen()->GetPackage()->GetName(), Second);
            TestEqual(TEXT("with what the first had not saved"), Stones(), 1);
            const FString Third = Folder / TEXT("L_Third");
            UEditorLevelUtils::AddLevelToWorld(LevelNowOpen(), *Part, ULevelStreamingAlwaysLoaded::StaticClass());
            LevelNowOpen()->GetLevels().Last()->GetPackage()->SetDirtyFlag(true);
            SaveAs(Third);
            const FMcpCapturedResponse Not = Replies.End(Third);
            TestTrue(TEXT("a sublevel with changes stands in the way: ") + Not.Message, Not.ErrorCode == TEXT("DIRTY_PACKAGES") && Not.Message.Contains(Part) && !FPackageName::DoesPackageExist(Third));
            TestTrue(TEXT("the first opens"), McpSafeOperations::McpSafeLoadMap(First));
            TestEqual(TEXT("as it was last saved"), Stones(), 0);
        }
        TestTrue(TEXT("back to the level from before"), PutBackAndClear(Before, Folder));
        return true;
    }));
    return true;
}

// The meshes of a saved level are read again in one sweep: the level is closed for it and opened again, the view where it was. One after
// the other, as the engine reads them, 77 models held a game's editor for over three minutes. With unsaved changes the level stays open.
bool FMcpLevelMeshesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    if (FMcpInflightLedger::Get().AnotherWaits(TEXT("level-meshes")))
    {
        AddWarning(TEXT("Not run: the call that runs this test counts as work in the open level, which then stays open. Run it from the command line."));
        return true;
    }
    struct FSeen
    {
        TArray<TWeakObjectPtr<UStaticMesh>> Meshes;
        FDelegateHandle Counts;
        int32 OneByOne = 0, Resolution = 0;
    };
    const TSharedRef<FSeen> Seen = MakeShared<FSeen>();
    Seen->Counts = FCoreUObjectDelegates::OnPackageReloaded.AddLambda([Seen](const EPackageReloadPhase Phase, FPackageReloadedEvent*) { Seen->OneByOne += Phase == EPackageReloadPhase::PrePackageLoad; });
    const FString Before = LevelNowOpen()->GetPackage()->GetName();
    const FString Folder = TEXT("/Game/McpReadAgain_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8), Level = Folder / TEXT("L_Read");
    const FVector Eye(1234.0, 567.0, 89.0);
    const auto View = []() -> FLevelEditorViewportClient*
    {
        const TArray<FLevelEditorViewportClient*> Views = McpHandlerUtils::GetLevelViewportClients();
        return Views.Num() > 0 ? Views[0] : nullptr;
    };
    const auto ReadAgain = [Folder](const FString& Id)
    {
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("action"), TEXT("reload_assets"));
        Payload->SetStringField(TEXT("folderPath"), Folder);
        UEngineWireSubsystem* const Bridge = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
        const auto Call = [&] { Bridge->RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr); };
        FMcpResponseCaptureRegistry::Get().Begin(Id, false);
        Bridge->IsProcessingAutomationRequest() ? Call() : Bridge->RunLatentReply(Id, TEXT("manage_asset reload_assets"), Call);
    };
    bool bReady = MakeLevelFile(Level) && McpSafeOperations::McpSafeLoadMap(Level);
    for (int32 At = 0; bReady && At < 5; ++At)
    {
        const FString Name = FString::Printf(TEXT("SM_%d"), At);
        UStaticMesh* const Mesh = DuplicateObject<UStaticMesh>(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone")), McpCreatePackageOrNull(Folder / Name), *Name);
        Mesh->SetFlags(RF_Public | RF_Standalone);
        bReady = McpSafeOperations::McpSafeAssetSave(Mesh);
        if (At < 4) LevelNowOpen()->SpawnActor<AStaticMeshActor>()->GetStaticMeshComponent()->SetStaticMesh(Mesh); // the last is worn by none
        Seen->Resolution = Mesh->GetLightMapResolution();
        Mesh->SetLightMapResolution(Seen->Resolution + 64); // in the editor alone, not in the file
        Seen->Meshes.Add(Mesh);
    }
    bReady = bReady && McpSafeOperations::McpSafeLevelSave(LevelNowOpen()->PersistentLevel, Level);
    if (TestTrue(TEXT("a saved level wears four of five meshes"), bReady))
    {
        if (View()) View()->SetViewLocation(Eye);
        ReadAgain(Level);
    }
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Seen, Before, Folder, Level, Eye, View, ReadAgain, bReady, Until = FPlatformTime::Seconds() + 60.0]() -> bool
    {
        FMcpResponseCaptureRegistry& Replies = FMcpResponseCaptureRegistry::Get();
        if (bReady && !Replies.HasReply(Level) && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        if (bReady)
        {
            const FMcpCapturedResponse Said = Replies.End(Level);
            TestTrue(TEXT("all five are read again: ") + Said.Message, Said.bSuccess && McpHandlerUtils::GetStringArrayField(Said.Result, TEXT("reloaded")).Num() == 5);
            TestEqual(TEXT("none by the engine, which goes over every object for each"), Seen->OneByOne, 0);
            TestEqual(TEXT("the level is open again"), LevelNowOpen()->GetPackage()->GetName(), Level);
            TestFalse(TEXT("what the editor held is gone"), Seen->Meshes.ContainsByPredicate([](const TWeakObjectPtr<UStaticMesh>& Each) { return Each.IsValid(); }));
            int32 Worn = 0;
            for (TActorIterator<AStaticMeshActor> It(LevelNowOpen()); It; ++It)
            {
                const UStaticMesh* const Mesh = It->GetStaticMeshComponent()->GetStaticMesh();
                Worn += Mesh && Mesh->GetLightMapResolution() == Seen->Resolution;
            }
            TestEqual(TEXT("and its actors wear what the files hold"), Worn, 4);
            TestNull(TEXT("what nothing uses is not read"), FindObject<UStaticMesh>(nullptr, *(Folder / TEXT("SM_4.SM_4"))));
            TestTrue(TEXT("the view is where it was"), !View() || View()->GetViewLocation().Equals(Eye, 1.0));

            UWorld* const Open = LevelNowOpen();
            Open->GetPackage()->SetDirtyFlag(true);
            ReadAgain(Folder);
            const FMcpCapturedResponse Slow = Replies.End(Folder);
            TestTrue(TEXT("with unsaved changes the level stays open: ") + Slow.Message, Slow.bSuccess && LevelNowOpen() == Open && Seen->OneByOne == 4);
            Open->GetPackage()->SetDirtyFlag(false);
        }
        FCoreUObjectDelegates::OnPackageReloaded.Remove(Seen->Counts);
        TestTrue(TEXT("back to the level from before"), PutBackAndClear(Before, Folder));
        return true;
    }));
    return true;
}

// A level that the open one streams in is opened by itself. It is in memory as long as the other is open, and the load gave up on it.
bool FMcpOpenSublevelTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const FString Before = LevelNowOpen()->GetPackage()->GetName();
    const FString Folder = TEXT("/Game/McpSublevel_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
    const FString Whole = Folder / TEXT("L_Whole"), Part = Folder / TEXT("L_Part");
    TestTrue(TEXT("two levels are saved"), MakeLevelFile(Whole) && MakeLevelFile(Part));
    if (TestTrue(TEXT("the whole opens"), McpSafeOperations::McpSafeLoadMap(Whole)))
    {
        UEditorLevelUtils::AddLevelToWorld(LevelNowOpen(), *Part, ULevelStreamingAlwaysLoaded::StaticClass());
        TestEqual(TEXT("with the part in it"), LevelNowOpen()->GetLevels().Num(), 2);
        TestTrue(TEXT("the part opens by itself"), McpSafeOperations::McpSafeLoadMap(Part));
        TestEqual(TEXT("and is the open level"), LevelNowOpen()->GetPackage()->GetName(), Part);
    }
    TestTrue(TEXT("back to the level from before"), PutBackAndClear(Before, Folder));
    return true;
}
#endif
