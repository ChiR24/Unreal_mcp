// Copyright (c) 2025 EngineWire Contributors
//
// Which actor files a director's claim on its Blueprint reads from disk (McpPhysicsDirector.h, ActorFileHeld), on a
// level of its own whose actors are one file each, as a World Partition map keeps them. A placed actor's file stands
// for the actor the editor holds. Once its region unloads (ULevel::RemoveLoadedActor, what World Partition's loader
// calls), the actor leaves its level's list but stays valid, its package loaded, until a later garbage collection: the
// file alone places it then, so a compile that runs before that collection still finds the director it would change.
// Loaded again, the file stands for the actor again; deleted in the editor, the editor still speaks for it (the file
// goes when the level is saved). A file never loaded stands for nothing.

#include "McpPhysicsDirector.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPhysicsDirectorFilesTest, "EngineWire.Physics.Director.ActorFiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPhysicsDirectorFilesTest::RunTest(const FString& Parameters)
{
    using McpPhysicsDirector::ActorFileHeld;
    // a level in memory, never saved, its actors one file each
    const FString Name = FString::Printf(TEXT("McpDirectorFiles_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    UPackage* MapPackage = McpCreatePackageOrNull(TEXT("/Temp/") + Name);
    UWorld* World = MapPackage ? UWorld::CreateWorld(EWorldType::Editor, false, FName(*Name), MapPackage, true) : nullptr;
    if (!TestNotNull(TEXT("a level of its own"), World))
    {
        return false;
    }
    ULevel* Level = World->PersistentLevel;
    Level->SetUseExternalActors(true);
    AActor* Director = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, FActorSpawnParameters());
    UPackage* File = Director ? Director->GetExternalPackage() : nullptr;
    if (TestNotNull(TEXT("an actor in a file of its own"), File))
    {
        const FString Path = File->GetName();
        TestTrue(TEXT("a placed actor's file stands for the actor the editor holds"), ActorFileHeld(Path));
        Level->RemoveLoadedActor(Director);
        TestTrue(TEXT("its region unloaded, the actor waits for garbage collection, valid, its file still loaded"), IsValid(Director) && FindPackage(nullptr, *Path) == File);
        TestFalse(TEXT("so the file alone places it"), ActorFileHeld(Path));
        Level->AddLoadedActor(Director);
        TestTrue(TEXT("its region loaded again, the file stands for it again"), ActorFileHeld(Path));
        World->EditorDestroyActor(Director, false);
        TestTrue(TEXT("deleted in the editor, the editor still speaks for its file"), ActorFileHeld(Path));
        File->SetDirtyFlag(false);
        File->MarkAsGarbage();
    }
    TestFalse(TEXT("a file never loaded stands for nothing"), ActorFileHeld(FString::Printf(TEXT("/Temp/__ExternalActors__/%s/0/AB/Unloaded"), *Name)));
    World->DestroyWorld(false);
    MapPackage->SetDirtyFlag(false);
    MapPackage->MarkAsGarbage();
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveRecoveryCopy, "EngineWire.Preservation.RecoveryCopy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveRecoveryCopy::RunTest(const FString&)
{
    const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/RecipeBefore") / FGuid::NewGuid().ToString());
    if (!TestTrue(TEXT("own recovery directory"), IFileManager::Get().MakeDirectory(*Dir, true))) return false;
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Dir, false, true); };
    FString Kept;
    {
        McpPhysicsDirector::FRecipeBefore::FSavedFile Copy;
        Copy.Aside = Dir / TEXT("before.uasset");
        if (!TestTrue(TEXT("saved contents"), FFileHelper::SaveStringToFile(TEXT("unmodified"), *Copy.Aside))) return false;
        Kept = Copy.Retain();
    }
    FString Text;
    TestTrue(TEXT("destruction does not remove failed rollback evidence"), FFileHelper::LoadFileToString(Text, *Kept) && Text == TEXT("unmodified"));
    return true;
}
#endif
