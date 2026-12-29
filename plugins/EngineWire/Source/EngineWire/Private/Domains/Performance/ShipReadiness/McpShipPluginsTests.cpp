// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Interfaces/IPluginManager.h"
#include "HAL/FileManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "ProjectDescriptor.h"
#include "Safety/McpSafeOperations.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpShipPluginsTest, "EngineWire.Performance.ShipReadinessPlugins",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A smart object's definition on disk, in a project that has not turned smart objects on itself: no engine's games have them, so
// the game would go without, and it is told. (Gameplay abilities are in every game of UE 5.9, by a toolset plugin that asks for them.)
bool FMcpShipPluginsTest::RunTest(const FString&)
{
    const TCHAR* const Plugin = TEXT("SmartObjects");
    UClass* const Definition = LoadObject<UClass>(nullptr, TEXT("/Script/SmartObjectsModule.SmartObjectDefinition"));
    const FProjectDescriptor* const Project = IProjectManager::Get().GetCurrentProject();
    if (!TestTrue(TEXT("the editor has smart objects, as EngineWire asks for them"), Definition && Project))
    {
        return false;
    }
    const FString Folder = FString::Printf(TEXT("/Game/_McpScratch/Ship%s"), *FGuid::NewGuid().ToString().Left(8)), Path = Folder / TEXT("SO_ShipProbe");
    const auto Told = [Plugin]
    {
        McpChangeJournal::LetRegistryReadSaves();
        const TArray<FString> All = McpShipReadiness::PluginsLeftOut();
        const FString* const One = All.FindByPredicate([Plugin](const FString& Each) { return Each.Contains(Plugin); });
        return One ? *One : FString();
    };
    const bool bOwn = Project->Plugins.ContainsByPredicate([Plugin](const FPluginReferenceDescriptor& Each) { return Each.bEnabled && Each.Name == Plugin; });
    const bool bBefore = !Told().IsEmpty();
    McpChangeJournal::FJournalState& State = McpChangeJournal::JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId, Id = TEXT("ship-plugins-test");
    State.RequestDepth = 1;
    State.RequestId = Id;
    UObject* const Probe = NewObject<UObject>(CreatePackage(*Path), Definition, TEXT("SO_ShipProbe"), RF_Public | RF_Standalone);
    FAssetRegistryModule::AssetCreated(Probe);
    TestTrue(TEXT("the definition is saved"), McpSafeAssetSave(Probe));
    TSet<FString> PluginsTold;
    const FString Reply = McpShipReadiness::SavedForLeftOut(Id, PluginsTold);
    TestEqual(TEXT("the call that saves it is told: ") + Reply, Reply.Contains(Path) && Reply.Contains(TEXT("enable_plugin SmartObjects")), !bOwn);
    TestTrue(TEXT("once"), McpShipReadiness::SavedForLeftOut(Id, PluginsTold).IsEmpty());
    McpChangeJournal::ForgetTouches(Id);
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    const FString Said = Told();
    TestEqual(TEXT("and package_project, unless the project has turned them on itself"), !Said.IsEmpty(), !bOwn);
    if (!Said.IsEmpty() && !bBefore)
    {
        TestTrue(TEXT("with what uses them and the way out: ") + Said, Said.Contains(Path) && Said.Contains(TEXT("enable_plugin SmartObjects")));
    }
    TestTrue(TEXT("the probe is deleted"), McpSafeOperations::McpSafeDeleteFolder(Folder));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpShipOwnProgramTest, "EngineWire.Performance.ShipReadinessOwnProgram",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The editor's Package menu has a program built for a project without code only when its plugins differ from those on by default.
// One that turned on what EngineWire asked for in games too (UE 5.8's First Person template turns on GameplayStateTree) did not
// differ on Windows. The packager, which looks at every platform, then missed that program: "Missing receipt".
bool FMcpShipOwnProgramTest::RunTest(const FString&)
{
    // The editor answers for the project it has loaded and stops at any other, so a probe is loaded for each question.
    const FString Probe = FPaths::CreateTempFilename(*FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()), TEXT("ShipProbe"), TEXT(".uproject"));
    const auto GetsItsOwn = [this, &Probe](const FString& Name)
    {
        FProjectDescriptor Project;
        if (!Name.IsEmpty()) { Project.Plugins.Add(FPluginReferenceDescriptor(Name, true)); }
        FText Why;
        return TestTrue(TEXT("the probe is loaded"), Project.Save(Probe, Why) && IProjectManager::Get().LoadProjectFile(Probe)) &&
            IPluginManager::Get().RequiresTempTargetForCodePlugin(IProjectManager::Get().GetCurrentProject(), FPlatformMisc::GetUBTPlatform(), EBuildConfiguration::Development, EBuildTargetType::Game, Why);
    };
    TestFalse(TEXT("a project that turns nothing on runs on the engine's program"), GetsItsOwn(FString()));
    FProjectDescriptor Without; // what a game has anyway is looked for without EngineWire: its own list is what is asked about
    Without.Plugins.Add(FPluginReferenceDescriptor(TEXT("EngineWire"), false));
    const TSet<FString> InEveryGame = McpShipReadiness::InTheGame(Without);
    for (const FString& Name : {FString(TEXT("GeometryScripting")), FString(TEXT("SmartObjects"))})
    {
        TestTrue(TEXT("one that turns this on gets a program that has it: ") + Name, InEveryGame.Contains(Name) || GetsItsOwn(Name));
    }
    TestTrue(TEXT("the project is loaded again"), IProjectManager::Get().LoadProjectFile(FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath())));
    IFileManager::Get().Delete(*Probe);
    return true;
}
#endif
