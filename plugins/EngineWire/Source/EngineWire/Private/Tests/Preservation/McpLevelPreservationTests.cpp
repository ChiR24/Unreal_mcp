// McpLevelPreservationTests.cpp — a level call keeps the level work already there: an unloaded sublevel's own entry, the map
// a person opened during an HLOD build, and a Blueprint at the path a level is packed to.

#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournal.h"
#include "Domains/Level/World/McpLevelWorldAccess.h"
#include "Domains/LevelStructure/McpLevelStructureActions.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveUnloadedStreamingEntry, "EngineWire.Preservation.UnloadedStreamingEntry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveUnloadedStreamingEntry::RunTest(const FString&)
{
    FPreviewScene Scene;
    auto* World = Scene.GetWorld();
    ULevelStreamingDynamic* Entry = NewObject<ULevelStreamingDynamic>(World, NAME_None, RF_Transient);
    const FString Path = TEXT("/Game/Maps/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    Entry->SetWorldAssetByPackageName(FName(*Path));
    Entry->LevelTransform = FTransform(FVector(4, 5, 6));
    Entry->SetShouldBeLoaded(false);
    World->AddStreamingLevel(Entry);
    TestTrue(TEXT("unloaded membership retained"), !Entry->GetLoadedLevel() && McpLevelHandlers::ExistingSublevel(*World, Path) == Entry);
    TestTrue(TEXT("retained authored transform"), Entry->LevelTransform.GetLocation() == FVector(4, 5, 6));
    World->RemoveStreamingLevel(Entry);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveHlodOwnership, "EngineWire.Preservation.HlodOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveHlodOwnership::RunTest(const FString&)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    TestFalse(TEXT("lost blank map never reopens an old map"), McpLevelStructure::CanReopen({}, McpChangeJournal::LatestSeq()));
    TestFalse(TEXT("changed world is kept"), McpLevelStructure::CanReopen(World, McpChangeJournal::LatestSeq() + 1));
    return true;
}

#if MCP_HAS_PACKED_LEVEL_ACTOR_BUILDER
#include "Engine/Blueprint.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreservePackedDestination, "EngineWire.Preservation.PackedDestination", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreservePackedDestination::RunTest(const FString&)
{
    const FString Name = TEXT("BPP_Keep_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* Package = McpCreatePackageOrNull(TEXT("/Temp/") + Name);
    if (!TestNotNull(TEXT("own package"), Package)) return false;
    UBlueprint* Prior = NewObject<UBlueprint>(Package, FName(*Name), RF_Public);
    const TSoftObjectPtr<UBlueprint> Path(Prior);
    FString Why, Code;
    TestNull(TEXT("prior output refused before packing"), McpLevelStructure::NewPackedBlueprint(Path, TSoftObjectPtr<UWorld>(), Why, Code));
    TestTrue(TEXT("same object untouched"), Code == TEXT("ASSET_EXISTS") && Path.Get() == Prior && Prior->GetOuter() == Package);
    Prior->ClearFlags(RF_Public);
    Package->SetDirtyFlag(false);
    Package->MarkAsGarbage();
    return true;
}
#endif
#endif
